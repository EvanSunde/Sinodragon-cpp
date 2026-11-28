// Hyprland backend: reads the compositor's event stream (.socket2.sock) and
// reports every focus change.

#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "keyboard_configurator/window_source.hpp"

namespace kb::cfg {

namespace {

std::string envOr(const char* key, const char* fallback) {
    const char* value = std::getenv(key);
    if (value != nullptr && *value != '\0') {
        return std::string(value);
    }
    return std::string(fallback != nullptr ? fallback : "");
}

}  // namespace

// The event socket for $HYPRLAND_INSTANCE_SIGNATURE when it is live; else any
// live instance's socket under $XDG_RUNTIME_DIR/hypr, for a daemon that
// started before Hyprland or outlived a restart of it (each instance gets a
// new signature).
std::string discoverHyprlandSocket() {
    const std::string signature = envOr("HYPRLAND_INSTANCE_SIGNATURE", "");
    const std::string base = runtimeDir() + "/hypr";
    if (!signature.empty()) {
        for (const std::string& dir : {base, std::string("/tmp/hypr")}) {
            const std::string path = dir + "/" + signature + "/.socket2.sock";
            if (socketIsLive(path)) {
                return path;
            }
        }
    }
    std::vector<std::string> candidates;
    for (const auto& instance : matchingEntries(base, "", "")) {
        candidates.push_back(instance + "/.socket2.sock");
    }
    return newestLiveSocket(candidates);
}

bool hyprlandAvailable() {
    return !discoverHyprlandSocket().empty();
}

class HyprlandWindowSource : public WindowSource {
public:
    explicit HyprlandWindowSource(std::string events_socket)
        : events_socket_(std::move(events_socket)) {}

    ~HyprlandWindowSource() override { stop(); }

    std::string id() const override { return "hyprland"; }

    void start(Callback callback) override {
        if (thread_.joinable()) {
            return;
        }
        callback_ = std::move(callback);
        stop_.store(false);
        thread_ = std::thread(&HyprlandWindowSource::runLoop, this);
    }

    void stop() override {
        stop_.store(true);
        if (thread_.joinable()) {
            thread_.join();
        }
    }


private:
    static int connectSocket(const std::string& path) {
        if (path.empty() || path.size() >= sizeof(sockaddr_un::sun_path)) {
            return -1;
        }
        const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
        if (fd < 0) {
            return -1;
        }
        sockaddr_un addr{};
        addr.sun_family = AF_UNIX;
        std::strncpy(addr.sun_path, path.c_str(), sizeof(addr.sun_path) - 1);
        if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
            ::close(fd);
            return -1;
        }
        return fd;
    }

    void handleLine(const std::string& line) {
        // "activewindow>>class,title" -- the title may itself contain commas,
        // so only the first one separates the two fields.
        static constexpr const char* kPrefix = "activewindow>>";
        if (line.rfind(kPrefix, 0) != 0) {
            return;
        }
        const std::string payload = line.substr(std::strlen(kPrefix));

        WindowInfo info;
        const auto comma = payload.find(',');
        if (comma == std::string::npos) {
            info.window_class = payload;
        } else {
            info.window_class = payload.substr(0, comma);
            info.title = payload.substr(comma + 1);
        }

        if (callback_) {
            callback_(info);
        }
    }

    void runLoop() {
        while (!stop_.load()) {
            // Resolved per attempt: a restarted Hyprland has a new signature.
            const int fd = connectSocket(events_socket_.empty() ? discoverHyprlandSocket()
                                                                : events_socket_);
            if (fd < 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1000));
                continue;
            }

            // Time the read out so the stop flag is checked regularly.
            timeval timeout{};
            timeout.tv_sec = 0;
            timeout.tv_usec = 200 * 1000;
            ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));

            std::string buffer;
            buffer.reserve(4096);
            char chunk[1024];

            while (!stop_.load()) {
                const ssize_t n = ::read(fd, chunk, sizeof(chunk));
                if (n <= 0) {
                    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
                        continue;
                    }
                    break;  // reconnect
                }
                buffer.append(chunk, chunk + n);

                std::size_t start = 0;
                for (;;) {
                    const auto newline = buffer.find('\n', start);
                    if (newline == std::string::npos) {
                        buffer.erase(0, start);
                        break;
                    }
                    handleLine(buffer.substr(start, newline - start));
                    start = newline + 1;
                }
            }

            ::close(fd);
            if (!stop_.load()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
            }
        }
    }

    std::string events_socket_;
    Callback callback_;
    std::atomic<bool> stop_{true};
    std::thread thread_;
};

std::unique_ptr<WindowSource> makeHyprlandWindowSource(const std::string& events_socket) {
    return std::make_unique<HyprlandWindowSource>(events_socket);
}

}  // namespace kb::cfg
