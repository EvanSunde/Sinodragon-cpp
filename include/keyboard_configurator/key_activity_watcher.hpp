#pragma once

#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "keyboard_configurator/input_devices.hpp"
#include "keyboard_configurator/key_activity.hpp"
#include "keyboard_configurator/keyboard_model.hpp"

namespace kb::cfg {

class KeyActivityWatcher {
public:
    KeyActivityWatcher(const KeyboardModel& model,
                       KeyActivityProviderPtr provider);
    ~KeyActivityWatcher();

    void start();
    void stop();

    // The keyboards being read, for the configurator. Thread-safe.
    [[nodiscard]] std::vector<std::string> devices() const { return devices_.describe(); }

private:
    const KeyboardModel& model_;
    KeyActivityProviderPtr provider_;

    // Declared before the thread so it outlives it on destruction.
    InputDeviceSet devices_;
    std::atomic<bool> stop_{false};
    std::thread thread_;

    void runLoop();
};

}  // namespace kb::cfg
