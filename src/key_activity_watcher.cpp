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
        if (ev.type == EV_KEY && ev.value == 1) {  // press, not release or repeat
            if (auto idx = model_.indexForKeycode(ev.code)) {
                provider_->recordKeyPress(*idx, 1.0);
            }
        }
    };
    while (!stop_.load()) {
        devices_.poll(on_event);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

}  // namespace kb::cfg
