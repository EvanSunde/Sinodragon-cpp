#pragma once

#include <chrono>
#include <ctime>

namespace kb::cfg {

// CLOCK_BOOTTIME as a std::chrono clock: monotonic like steady_clock, but it
// keeps counting while the machine is suspended. Use it for wall-time promises
// to the user ("hold this profile for 1h") and, against steady_clock, to tell
// that a suspend happened.
struct BootClock {
    using duration = std::chrono::nanoseconds;
    using rep = duration::rep;
    using period = duration::period;
    using time_point = std::chrono::time_point<BootClock>;
    static constexpr bool is_steady = true;

    static time_point now() noexcept {
        timespec ts{};
        ::clock_gettime(CLOCK_BOOTTIME, &ts);
        return time_point(std::chrono::seconds(ts.tv_sec) + std::chrono::nanoseconds(ts.tv_nsec));
    }
};

}  // namespace kb::cfg
