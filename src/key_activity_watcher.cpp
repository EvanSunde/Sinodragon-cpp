#include "keyboard_configurator/key_activity_watcher.hpp"

#include <chrono>

namespace kb::cfg {

KeyActivityWatcher::KeyActivityWatcher(const KeyboardModel& model,
                                       KeyActivityProviderPtr provider)
    : model_(model),
      provider_(std::move(provider)),
      devices_("[KeyActivity]", "reactive effects and games cannot read keystrokes") {}

KeyActivityWatcher::~KeyActivityWatcher() { stop(); }

void KeyActivityWatcher::start() {
    if (!provider_) return;
    if (thread_.joinable()) return;
    stop_.store(false);
    devices_.rescan();
    provider_->setKeyCount(model_.keyCount());
    thread_ = std::thread(&KeyActivityWatcher::runLoop, this);
}

void KeyActivityWatcher::stop() {
    stop_.store(true);
    if (thread_.joinable()) {
        thread_.join();
    }
    devices_.closeAll();
}

void KeyActivityWatcher::runLoop() {
    const auto on_event = [this](const input_event& ev) {
        if (ev.type != EV_KEY || ev.value == 2) {  // 2 is autorepeat: not a new press
            return;
        }
        if (auto idx = model_.indexForKeycode(ev.code)) {
            if (ev.value == 1) {
                provider_->recordKeyPress(*idx, 1.0);
            } else {
                provider_->recordKeyRelease(*idx);
            }
        }
    };
    while (!stop_.load()) {
        devices_.poll(on_event);
        // The keyboard's own Caps Lock LED is the truth, whoever toggled it.
        provider_->setCapsLock(devices_.anyLedOn(LED_CAPSL));
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

}  // namespace kb::cfg
