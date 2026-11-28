#include "keyboard_configurator/window_source.hpp"

#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <system_error>
#include <thread>

namespace kb::cfg {

namespace {

std::string backendList() {
    std::string out;
    for (const auto& name : availableWindowSources()) {
        if (!out.empty()) {
            out += ", ";
        }
        out += name;
    }
    return out;
}

}  // namespace

// Defined by the per-backend translation units.
std::unique_ptr<WindowSource> makeHyprlandWindowSource(const std::string& events_socket);
std::unique_ptr<WindowSource> makeNiriWindowSource(const std::string& socket_path);
std::unique_ptr<WindowSource> makeSwayWindowSource(const std::string& socket_path);
std::unique_ptr<WindowSource> makeX11WindowSource();

std::string runtimeDir() {
    const char* value = std::getenv("XDG_RUNTIME_DIR");
    if (value != nullptr && *value != '\0') {
        return std::string(value);
    }
    return "/run/user/" + std::to_string(::getuid());
}

bool socketIsLive(const std::string& path) {
    if (path.empty() || path.size() >= sizeof(sockaddr_un::sun_path)) {
        return false;
    }
    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        return false;
    }
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::strncpy(addr.sun_path, path.c_str(), sizeof(addr.sun_path) - 1);
    // A socket file left behind by a crashed compositor still exists but
    // refuses connections, which is exactly what this tells apart.
    const bool live = ::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0;
    ::close(fd);
    return live;
}

std::vector<std::string> matchingEntries(const std::string& dir, const std::string& prefix,
                                         const std::string& suffix) {
    namespace fs = std::filesystem;
    std::vector<std::string> out;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = it->path().filename().string();
        if (name.size() < prefix.size() + suffix.size()) {
            continue;
        }
        if (name.compare(0, prefix.size(), prefix) != 0) {
            continue;
        }
        if (name.compare(name.size() - suffix.size(), suffix.size(), suffix) != 0) {
            continue;
        }
        out.push_back(it->path().string());
    }
    return out;
}

std::string newestLiveSocket(const std::vector<std::string>& candidates) {
    namespace fs = std::filesystem;
    std::string best;
    fs::file_time_type best_time{};
    for (const auto& path : candidates) {
        std::error_code ec;
        const auto time = fs::last_write_time(path, ec);
        if (ec || (!best.empty() && time <= best_time)) {
            continue;
        }
        if (!socketIsLive(path)) {
            continue;
        }
        best = path;
        best_time = time;
    }
    return best;
}

std::vector<std::string> availableWindowSources() {
    std::vector<std::string> sources{"hyprland", "niri", "sway"};
#ifdef SINODRAGON_HAVE_X11
    sources.emplace_back("x11");
#endif
    return sources;
}

namespace {

// Which backend's compositor is running right now, or nullptr. Wayland
// backends come before X11 because all of them can also have DISPLAY set for
// Xwayland, and their native protocols report app ids more accurately.
std::unique_ptr<WindowSource> detectRunning(const std::string& events_socket) {
    if (hyprlandAvailable()) {
        return makeHyprlandWindowSource(events_socket);
    }
    if (niriAvailable()) {
        return makeNiriWindowSource(events_socket);
    }
    if (swayAvailable()) {
        return makeSwayWindowSource(events_socket);
    }
    if (x11Available()) {
        if (auto source = makeX11WindowSource()) {
            return source;
        }
    }
    return nullptr;
}

// Stands in for a backend until a compositor shows up. At login systemd
// starts the daemon from default.target or graphical-session.target, which
// can be seconds before the compositor has created its socket; detecting once
// and giving up would leave window switching off for the whole session.
class PendingWindowSource : public WindowSource {
public:
    explicit PendingWindowSource(std::string events_socket)
        : events_socket_(std::move(events_socket)) {}

    ~PendingWindowSource() override { stop(); }

    std::string id() const override { return "auto (waiting for a compositor)"; }

    void start(Callback callback) override {
        if (thread_.joinable()) {
            return;
        }
        callback_ = std::move(callback);
        stopping_ = false;
        thread_ = std::thread(&PendingWindowSource::runLoop, this);
    }

    void stop() override {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopping_ = true;
        }
        wake_.notify_all();
        if (thread_.joinable()) {
            thread_.join();
        }
        // Only touched by the loop thread until the join above.
        if (inner_) {
            inner_->stop();
            inner_.reset();
        }
    }

private:
    void runLoop() {
        using namespace std::chrono_literals;
        // For the first minute look often: at login the compositor is
        // normally a few seconds behind us. After that, fall back -- the
        // default profile stays up and sinoctl drives it -- and only glance
        // every 30 s, so a compositor started by hand later is still picked up
        // without costing anything meaningful while there is none.
        constexpr auto kEagerWindow = 60s;
        constexpr auto kEagerDelay = 1s;
        constexpr auto kFallbackDelay = 30s;
        const auto started = std::chrono::steady_clock::now();
        bool fell_back = false;
        for (;;) {
            if (auto source = detectRunning(events_socket_)) {
                std::cout << "[Window] Compositor appeared; using the " << source->id()
                          << " backend.\n";
                source->start(callback_);
                inner_ = std::move(source);
                return;
            }
            const bool eager = std::chrono::steady_clock::now() - started < kEagerWindow;
            if (!eager && !fell_back) {
                std::cerr << "[Window] No compositor after "
                          << std::chrono::duration_cast<std::chrono::seconds>(kEagerWindow).count()
                          << " s; staying on the default profile. Checking every "
                          << std::chrono::duration_cast<std::chrono::seconds>(kFallbackDelay).count()
                          << " s in case one starts later.\n";
                fell_back = true;
            }
            std::unique_lock<std::mutex> lock(mutex_);
            if (wake_.wait_for(lock, eager ? kEagerDelay : kFallbackDelay,
                               [this] { return stopping_; })) {
                return;
            }
        }
    }

    std::string events_socket_;
    Callback callback_;
    std::unique_ptr<WindowSource> inner_;

    std::mutex mutex_;
    std::condition_variable wake_;
    bool stopping_{true};
    std::thread thread_;
};

}  // namespace

std::unique_ptr<WindowSource> createWindowSource(const std::string& preferred,
                                                 const std::string& events_socket) {
    std::string choice;
    choice.reserve(preferred.size());
    for (char ch : preferred) {
        choice.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }

    if (choice == "none" || choice == "off") {
        return nullptr;
    }

    // A pinned Wayland backend retries its socket on its own, and resolves it
    // afresh on every attempt, so it need not exist yet.
    if (choice == "hyprland") {
        return makeHyprlandWindowSource(events_socket);
    }
    if (choice == "niri") {
        return makeNiriWindowSource(events_socket);
    }
    if (choice == "sway" || choice == "i3") {
        return makeSwayWindowSource(events_socket);
    }
    if (choice == "x11") {
        auto source = makeX11WindowSource();
        if (!source) {
            std::cerr << "[Window] This build has no X11 support (libX11 was not found at build "
                         "time).\n";
        }
        return source;
    }
    if (!choice.empty() && choice != "auto") {
        std::cerr << "[Window] Unknown window_source '" << preferred << "'; this build has: "
                  << backendList() << ". Falling back to auto.\n";
    }

    if (auto source = detectRunning(events_socket)) {
        return source;
    }

    std::cerr << "[Window] No compositor running yet (looked for: " << backendList()
              << "); will keep looking.\n"
                 "         Until one appears, drive it yourself with: sinoctl profile <name>\n";
    return std::make_unique<PendingWindowSource>(events_socket);
}

}  // namespace kb::cfg
