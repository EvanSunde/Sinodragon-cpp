#include "keyboard_configurator/key_activity.hpp"

#include <algorithm>
#include <limits>

namespace kb::cfg {

KeyActivityProvider::KeyActivityProvider(std::size_t key_count,
                                         double history_window_seconds)
    : start_time_(std::chrono::steady_clock::now()),
      history_window_seconds_(history_window_seconds),
      key_count_(key_count),
      held_since_(key_count, -1.0) {}

void KeyActivityProvider::setKeyCount(std::size_t key_count) {
    std::lock_guard<std::mutex> lock(mutex_);
    key_count_ = key_count;
    events_.clear();
    held_since_.assign(key_count, -1.0);
    // next_sequence_ keeps counting: cursors held by effects stay valid.
}

void KeyActivityProvider::recordKeyPress(std::size_t key_index, double intensity) {
    std::function<void()> listener;
    {
        const double t = nowSeconds();
        std::lock_guard<std::mutex> lock(mutex_);
        if (key_index >= key_count_) {
            return;
        }
        events_.push_back(Event{key_index, t, intensity, next_sequence_++});
        last_press_ = t;
        if (key_index < held_since_.size()) {
            held_since_[key_index] = t;
        }
        pruneStaleEvents(t);
        listener = listener_;
    }
    if (listener) {
        listener();
    }
}

void KeyActivityProvider::recordKeyRelease(std::size_t key_index) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (key_index < held_since_.size()) {
        held_since_[key_index] = -1.0;
    }
}

std::vector<KeyActivityProvider::Event> KeyActivityProvider::recentEvents(double window_seconds) const {
    const double t = nowSeconds();
    const double window = std::clamp(window_seconds, 0.0, history_window_seconds_);
    std::lock_guard<std::mutex> lock(mutex_);
    pruneStaleEvents(t);
    std::vector<Event> out;
    const double cutoff = t - window;
    for (const auto& ev : events_) {
        if (ev.time_seconds >= cutoff) {
            out.push_back(ev);
        }
    }
    return out;
}

std::vector<KeyActivityProvider::Event> KeyActivityProvider::eventsSince(std::uint64_t& cursor) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<Event> out;
    // Newest are at the back; walk back to the first one we have not seen.
    auto it = events_.end();
    while (it != events_.begin() && std::prev(it)->sequence > cursor) {
        --it;
    }
    for (; it != events_.end(); ++it) {
        out.push_back(*it);
    }
    cursor = std::max(cursor, next_sequence_ - 1);
    return out;
}

std::uint64_t KeyActivityProvider::latestSequence() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return next_sequence_ - 1;
}

std::vector<std::size_t> KeyActivityProvider::heldKeys() const {
    const double t = nowSeconds();
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::size_t> out;
    for (std::size_t i = 0; i < held_since_.size(); ++i) {
        if (held_since_[i] >= 0.0 && t - held_since_[i] < kHeldTimeout) {
            out.push_back(i);
        }
    }
    return out;
}

double KeyActivityProvider::secondsSinceLastPress() const {
    const double t = nowSeconds();
    std::lock_guard<std::mutex> lock(mutex_);
    return last_press_ < 0.0 ? std::numeric_limits<double>::max() : t - last_press_;
}

void KeyActivityProvider::setCapsLock(bool on) {
    if (caps_lock_.exchange(on) == on) return;
    std::function<void()> listener;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        listener = listener_;
    }
    if (listener) listener();
}

void KeyActivityProvider::setPressListener(std::function<void()> listener) {
    std::lock_guard<std::mutex> lock(mutex_);
    listener_ = std::move(listener);
}

double KeyActivityProvider::nowSeconds() const {
    using namespace std::chrono;
    return duration<double>(steady_clock::now() - start_time_).count();
}

void KeyActivityProvider::pruneStaleEvents(double current_time) const {
    const double cutoff = current_time - history_window_seconds_;
    while (!events_.empty() && events_.front().time_seconds < cutoff) {
        events_.pop_front();
    }
}

}  // namespace kb::cfg
