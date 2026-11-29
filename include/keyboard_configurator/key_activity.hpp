#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace kb::cfg {

// The bus key presses travel on, from the evdev watcher to every effect.
//
// Two ways to read it:
//  - recentEvents(window): everything pressed in the last `window` seconds.
//    Fine for effects that re-derive their whole state each frame.
//  - eventsSince(cursor): every press exactly once, however the frames fall.
//    A time window can miss a press that lands between two slow frames, or see
//    one twice across two fast ones; a sequence cursor cannot.
class KeyActivityProvider {
public:
    struct Event {
        std::size_t key_index{0};
        double time_seconds{0.0};
        double intensity{1.0};
        std::uint64_t sequence{0};  // strictly increasing, never reused
    };

    KeyActivityProvider(std::size_t key_count = 0u,
                        double history_window_seconds = 2.5);

    void setKeyCount(std::size_t key_count);

    void recordKeyPress(std::size_t key_index, double intensity = 1.0);
    void recordKeyRelease(std::size_t key_index);

    [[nodiscard]] std::vector<Event> recentEvents(double window_seconds) const;

    // Presses with a sequence number above `cursor`, oldest first; advances
    // `cursor` past them. Start a cursor at latestSequence() to skip history.
    [[nodiscard]] std::vector<Event> eventsSince(std::uint64_t& cursor) const;
    [[nodiscard]] std::uint64_t latestSequence() const;

    // Keys physically held down right now. A key not released within
    // kHeldTimeout is dropped, so a release lost to an unplug cannot leave a
    // key glowing forever.
    [[nodiscard]] std::vector<std::size_t> heldKeys() const;

    // Seconds since the last press, or a large number when there has been none.
    [[nodiscard]] double secondsSinceLastPress() const;

    [[nodiscard]] double nowSeconds() const;

    // Called (on the watcher thread, outside the lock) after every press, so
    // the renderer can wake at once instead of waiting out its frame interval.
    void setPressListener(std::function<void()> listener);

    // Caps Lock as the keyboard's own LED reports it. Setting it wakes the
    // renderer like a press does.
    void setCapsLock(bool on);
    [[nodiscard]] bool capsLock() const noexcept { return caps_lock_.load(); }

private:
    static constexpr double kHeldTimeout = 20.0;

    const std::chrono::steady_clock::time_point start_time_;
    double history_window_seconds_;
    std::size_t key_count_;

    mutable std::mutex mutex_;
    mutable std::deque<Event> events_;
    std::uint64_t next_sequence_{1};
    double last_press_{-1.0};
    std::vector<double> held_since_;  // < 0 when the key is up
    std::function<void()> listener_;
    std::atomic<bool> caps_lock_{false};

    void pruneStaleEvents(double current_time) const;
};

using KeyActivityProviderPtr = std::shared_ptr<KeyActivityProvider>;

}  // namespace kb::cfg
