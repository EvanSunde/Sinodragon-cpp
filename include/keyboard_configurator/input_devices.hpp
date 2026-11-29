#pragma once

#include <chrono>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include <linux/input.h>

struct libevdev;

namespace kb::cfg {

// The set of keyboard evdev nodes a watcher reads, kept current for the life
// of the daemon. Keyboards come and go -- an unplug, a USB reset on resume, a
// udev rule granting access after we started -- so the set is rescanned every
// few seconds and a node that reports ENODEV is dropped rather than polled
// forever. Not thread-safe: owned and used by one watcher thread.
class InputDeviceSet {
public:
    // `tag` prefixes log lines ("[KeyActivity]"); `purpose` finishes the
    // permission warning ("reactive effects and games cannot read keystrokes").
    InputDeviceSet(std::string tag, std::string purpose);
    ~InputDeviceSet();

    InputDeviceSet(const InputDeviceSet&) = delete;
    InputDeviceSet& operator=(const InputDeviceSet&) = delete;

    // Opens keyboards that appeared since the last scan. Cheap; called by
    // poll() on its own schedule, and once up front by the owner.
    void rescan();

    // Reads every pending event from every device. `on_event` sees only live
    // events: after a SYN_DROPPED the device is resynced silently, so a key
    // that went down and up during the overflow is not reported as a press.
    // Rescans when one is due.
    void poll(const std::function<void(const input_event&)>& on_event);

    // True when any open keyboard currently has `code` held down, according
    // to libevdev's own (resync-corrected) key state.
    [[nodiscard]] bool anyKeyDown(unsigned int code) const;

    // True when any open keyboard has this LED (LED_CAPSL, ...) lit.
    [[nodiscard]] bool anyLedOn(unsigned int code) const;

    [[nodiscard]] std::size_t size() const noexcept { return devices_.size(); }

    // "Name (/dev/input/eventN)" for every open device. Unlike the rest of
    // this class it is safe from any thread, for the configurator's status bar.
    [[nodiscard]] std::vector<std::string> describe() const;

    void closeAll();

private:
    struct Device {
        std::string node;
        int fd{-1};
        libevdev* dev{nullptr};
    };

    static void closeDevice(Device& device);

    std::string tag_;
    std::string purpose_;
    std::vector<Device> devices_;
    void publish();
    mutable std::mutex published_mutex_;
    std::vector<std::string> published_;
    std::chrono::steady_clock::time_point next_scan_{};
    bool warned_denied_{false};
    bool warned_missing_dir_{false};
};

}  // namespace kb::cfg
