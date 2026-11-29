#include "keyboard_configurator/subprocess.hpp"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>

extern char** environ;

namespace kb::cfg {

ChildProcess::~ChildProcess() { stop(); }

bool ChildProcess::start(const std::vector<std::string>& argv) {
    stop();
    if (argv.empty()) return false;
    int pipefd[2];
    if (::pipe2(pipefd, O_CLOEXEC) != 0) return false;

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, pipefd[1], STDOUT_FILENO);
    posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);

    std::vector<char*> args;
    for (const auto& a : argv) args.push_back(const_cast<char*>(a.c_str()));
    args.push_back(nullptr);

    pid_t pid = -1;
    const int rc = ::posix_spawnp(&pid, args[0], &actions, nullptr, args.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    ::close(pipefd[1]);
    if (rc != 0) {
        ::close(pipefd[0]);
        return false;
    }
    pid_ = pid;
    fd_ = pipefd[0];
    pending_.clear();
    finished_ = false;
    return true;
}

void ChildProcess::stop() {
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
    if (pid_ > 0) {
        ::kill(pid_, SIGTERM);
        // Reap it; give it a moment, then insist.
        for (int i = 0; i < 20; ++i) {
            if (::waitpid(pid_, nullptr, WNOHANG) != 0) {
                pid_ = -1;
                return;
            }
            ::usleep(10000);
        }
        ::kill(pid_, SIGKILL);
        ::waitpid(pid_, nullptr, 0);
        pid_ = -1;
    }
}

long ChildProcess::read(char* buffer, std::size_t size, int timeout_ms) {
    if (fd_ < 0 || finished_) return -1;
    pollfd p{fd_, POLLIN, 0};
    const int ready = ::poll(&p, 1, timeout_ms);
    if (ready == 0) return 0;
    if (ready < 0) return errno == EINTR ? 0 : -1;
    const ssize_t n = ::read(fd_, buffer, size);
    if (n <= 0) {
        finished_ = true;
        return -1;
    }
    return static_cast<long>(n);
}

bool ChildProcess::readLine(std::string& line, int timeout_ms) {
    for (;;) {
        if (const auto nl = pending_.find('\n'); nl != std::string::npos) {
            line = pending_.substr(0, nl);
            pending_.erase(0, nl + 1);
            return true;
        }
        char chunk[512];
        const long n = read(chunk, sizeof chunk, timeout_ms);
        if (n <= 0) return false;
        pending_.append(chunk, static_cast<std::size_t>(n));
        if (pending_.size() > 65536) pending_.clear();  // a runaway line: drop it
    }
}

std::string ChildProcess::capture(const std::vector<std::string>& argv, int timeout_ms) {
    ChildProcess child;
    if (!child.start(argv)) return {};
    std::string out;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    char chunk[512];
    while (out.size() < 4096) {
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
                              deadline - std::chrono::steady_clock::now()).count();
        if (left <= 0) break;
        const long n = child.read(chunk, sizeof chunk, static_cast<int>(left));
        if (n <= 0) break;
        out.append(chunk, static_cast<std::size_t>(n));
    }
    return out;
}

}  // namespace kb::cfg
