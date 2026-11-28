// sinoctl -- command line client for the Sinodragon daemon's control socket.
//
//   sinoctl profile magma
//   sinoctl brightness 40
//   sinoctl set 3 speed 0.9
//   sinoctl status
//
// Bind it to a compositor shortcut, call it from a script, or use it to poke
// a daemon that is running under systemd with no terminal attached.

#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <fcntl.h>
#include <sys/wait.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include "keyboard_configurator/control_server.hpp"

namespace {

std::string usage() {
    return "Usage: sinoctl [--socket <path>] <command> [args...]\n"
           "\n"
           "Commands are passed straight to the daemon. Try `sinoctl help`\n"
           "for the list it supports.\n"
           "\n"
           "  sinoctl ui [--print]  open the configurator (a Chromium-family browser\n"
           "                        in app mode when one is installed, otherwise your\n"
           "                        default browser); --print only prints its address.\n"
           "                        $SINODRAGON_BROWSER overrides the browser.\n"
           "\n"
           "Options:\n"
           "  -s, --socket <path>   Control socket (default: $XDG_RUNTIME_DIR/sinodragon.sock)\n"
           "  -h, --help            Show this help";
}

int connectTo(const std::string& path) {
    if (path.size() >= sizeof(sockaddr_un::sun_path)) {
        std::cerr << "sinoctl: socket path too long\n";
        return -1;
    }

    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        std::cerr << "sinoctl: socket(): " << std::strerror(errno) << '\n';
        return -1;
    }

    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::strncpy(addr.sun_path, path.c_str(), sizeof(addr.sun_path) - 1);

    if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        std::cerr << "sinoctl: cannot reach the daemon at " << path << ": " << std::strerror(errno)
                  << "\nIs it running? Try: sinodragon --daemon\n";
        ::close(fd);
        return -1;
    }
    return fd;
}

bool writeAll(int fd, const std::string& data) {
    std::size_t written = 0;
    while (written < data.size()) {
        const ssize_t n = ::write(fd, data.data() + written, data.size() - written);
        if (n > 0) {
            written += static_cast<std::size_t>(n);
        } else if (!(n < 0 && errno == EINTR)) {
            return false;
        }
    }
    return true;
}

// A Chromium-family browser gives the configurator a window of its own with
// --app; anything else gets the address through xdg-open.
std::string findAppBrowser() {
    namespace fs = std::filesystem;
    const char* path_env = std::getenv("PATH");
    if (path_env == nullptr) {
        return {};
    }
    static const char* kCandidates[] = {
        "chromium", "chromium-browser", "google-chrome-stable", "google-chrome",
        "brave", "brave-browser", "microsoft-edge-stable", "microsoft-edge", "vivaldi-stable", "vivaldi",
    };
    for (const char* name : kCandidates) {
        std::string dirs = path_env;
        std::size_t start = 0;
        while (start <= dirs.size()) {
            const std::size_t end = dirs.find(':', start);
            const std::string dir = dirs.substr(start, end == std::string::npos ? std::string::npos : end - start);
            if (!dir.empty()) {
                const fs::path candidate = fs::path(dir) / name;
                if (::access(candidate.c_str(), X_OK) == 0) {
                    return candidate.string();
                }
            }
            if (end == std::string::npos) {
                break;
            }
            start = end + 1;
        }
    }
    return {};
}

// Starts the browser detached from this terminal: sinoctl returns at once and
// closing the terminal does not close the window.
bool launchDetached(const std::vector<std::string>& argv) {
    const pid_t pid = ::fork();
    if (pid < 0) {
        return false;
    }
    if (pid == 0) {
        ::setsid();
        if (::fork() != 0) {
            ::_exit(0);
        }
        const int null_fd = ::open("/dev/null", O_RDWR);
        if (null_fd >= 0) {
            ::dup2(null_fd, STDIN_FILENO);
            ::dup2(null_fd, STDOUT_FILENO);
            ::dup2(null_fd, STDERR_FILENO);
        }
        std::vector<char*> args;
        for (const auto& a : argv) {
            args.push_back(const_cast<char*>(a.c_str()));
        }
        args.push_back(nullptr);
        ::execvp(args[0], args.data());
        ::_exit(127);
    }
    int status = 0;
    ::waitpid(pid, &status, 0);
    return true;
}

int openUi(const std::string& url, bool print_only) {
    if (url.rfind("http://", 0) != 0) {
        std::cerr << "sinoctl: " << url << '\n';
        return 1;
    }
    if (print_only) {
        std::cout << url << '\n';
        return 0;
    }
    std::vector<std::string> argv;
    if (const char* custom = std::getenv("SINODRAGON_BROWSER"); custom != nullptr && *custom != '\0') {
        argv = {custom, url};
    } else if (const std::string browser = findAppBrowser(); !browser.empty()) {
        argv = {browser, "--app=" + url, "--new-window"};
    } else {
        argv = {"xdg-open", url};
    }
    if (!launchDetached(argv)) {
        std::cerr << "sinoctl: could not start a browser; open this address yourself:\n" << url << '\n';
        return 1;
    }
    std::cout << "Opening the configurator with " << std::filesystem::path(argv[0]).filename().string()
              << ".\nIf no window appears, open: " << url << '\n';
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    std::string socket_path = kb::cfg::defaultControlSocketPath();
    std::vector<std::string> words;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (!words.empty()) {
            words.push_back(arg);  // everything after the command is its own
        } else if (arg == "-h" || arg == "--help") {
            std::cout << usage() << '\n';
            return 0;
        } else if (arg == "-s" || arg == "--socket") {
            if (i + 1 >= argc) {
                std::cerr << "sinoctl: " << arg << " needs a path\n";
                return 2;
            }
            socket_path = argv[++i];
        } else {
            words.push_back(arg);
        }
    }

    if (words.empty()) {
        std::cerr << usage() << '\n';
        return 2;
    }

    const bool ui = words[0] == "ui";
    const bool ui_print = ui && words.size() > 1 && words[1] == "--print";
    if (ui) {
        words = {"ui"};
    }

    std::string command;
    for (std::size_t i = 0; i < words.size(); ++i) {
        if (i > 0) {
            command += ' ';
        }
        command += words[i];
    }

    const int fd = connectTo(socket_path);
    if (fd < 0) {
        return 1;
    }

    if (!writeAll(fd, command + "\n")) {
        std::cerr << "sinoctl: failed to send command\n";
        ::close(fd);
        return 1;
    }
    ::shutdown(fd, SHUT_WR);

    std::string reply;
    char chunk[1024];
    for (;;) {
        const ssize_t n = ::read(fd, chunk, sizeof(chunk));
        if (n > 0) {
            reply.append(chunk, chunk + static_cast<std::size_t>(n));
            continue;
        }
        if (n < 0 && errno == EINTR) {
            continue;
        }
        break;
    }
    ::close(fd);

    if (ui) {
        while (!reply.empty() && (reply.back() == '\n' || reply.back() == '\r')) {
            reply.pop_back();
        }
        return openUi(reply, ui_print);
    }

    if (!reply.empty()) {
        std::cout << reply;
        if (reply.back() != '\n') {
            std::cout << '\n';
        }
    }

    // Let scripts branch on failure without parsing prose. The daemon starts
    // every rejection with one of these.
    static const char* kFailurePrefixes[] = {
        "Unknown command", "Usage:", "No such profile", "Invalid ",
        "No '",            "No game", "Rejected:",      "Reload failed",
    };
    for (const char* prefix : kFailurePrefixes) {
        if (reply.rfind(prefix, 0) == 0) {
            return 1;
        }
    }
    return 0;
}
