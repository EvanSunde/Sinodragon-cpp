#pragma once

#include <sys/types.h>

#include <string>
#include <vector>

namespace kb::cfg {

// A child process whose stdout we read: `pactl subscribe` for volume
// changes, `parec` for audio. Started without a shell; stop() (and the
// destructor) end it, so nothing is left running behind the daemon.
class ChildProcess {
public:
    ChildProcess() = default;
    ~ChildProcess();
    ChildProcess(const ChildProcess&) = delete;
    ChildProcess& operator=(const ChildProcess&) = delete;

    // False when it could not be started (not installed, say).
    bool start(const std::vector<std::string>& argv);
    void stop();
    [[nodiscard]] bool running() const noexcept { return pid_ > 0 && !finished_; }
    // The child closed its output (exited): readLine() returning false then
    // means "gone", not just "nothing yet".
    [[nodiscard]] bool finished() const noexcept { return finished_; }

    // Up to `size` bytes, waiting at most `timeout_ms`. 0 on timeout,
    // -1 when the child has exited or the pipe broke.
    long read(char* buffer, std::size_t size, int timeout_ms);

    // One line without its newline; false on timeout or exit.
    bool readLine(std::string& line, int timeout_ms);

    // Runs a command to completion and returns its stdout (first 4 KiB).
    static std::string capture(const std::vector<std::string>& argv, int timeout_ms = 1500);

private:
    pid_t pid_{-1};
    int fd_{-1};
    std::string pending_;
    bool finished_{false};
};

}  // namespace kb::cfg
