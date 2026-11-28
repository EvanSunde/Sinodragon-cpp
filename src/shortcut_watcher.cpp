#include "keyboard_configurator/shortcut_watcher.hpp"

#include <fcntl.h>
#include <unistd.h>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <cerrno>
#include <algorithm>
#include <vector>

#include <linux/input-event-codes.h>

#include "keyboard_configurator/runtime.hpp"
#include "keyboard_configurator/keyboard_model.hpp"

namespace kb::cfg {

ShortcutWatcher::ShortcutWatcher(const KeyboardModel& model,
                                 Runtime& runtime,
                                 const HyprConfig& hypr,
                                 std::size_t key_count)
    : model_(model),
      runtime_(runtime),
      hypr_(hypr),
      key_count_(key_count),
      devices_("[Shortcut]", "the shortcut overlay will not respond") {
    compileShortcuts();
}

// Resolving every key label to an index up front keeps the hot path -- a
// modifier press -- a single hash lookup.
void ShortcutWatcher::compileShortcuts() {
    overlay_valid_ = hypr_.shortcuts_overlay_preset_index >= 0;
    overlay_index_ = overlay_valid_ ? static_cast<std::size_t>(hypr_.shortcuts_overlay_preset_index) : 0;

    compiled_.clear();
    for (const auto& [name, profile] : hypr_.shortcuts) {
        CompiledProfile compiled;
        for (const auto& [modmask, labels] : profile.combos) {
            std::vector<std::size_t> indices;
            indices.reserve(labels.size());
            for (const auto& label : labels) {
                if (auto idx = model_.indexForKey(label)) {
                    indices.push_back(*idx);
                }
            }
            compiled.combos.emplace(modmask, std::move(indices));
        }
        compiled_.emplace(name, std::move(compiled));
    }
}

void ShortcutWatcher::reconfigure(const HyprConfig& hypr) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    hypr_ = hypr;
    compileShortcuts();
    updateActiveShortcutFromClass();
    // engaged_ refers to preset indices that no longer exist after a reload.
    engaged_ = false;
    applyMaskForMods(mods_.load());
}

ShortcutWatcher::~ShortcutWatcher() { stop(); }

void ShortcutWatcher::start() {
    if (!overlay_valid_) return;
    if (thread_.joinable()) return;
    stop_.store(false);
    devices_.rescan();
    thread_ = std::thread(&ShortcutWatcher::runLoop, this);
}

void ShortcutWatcher::stop() {
    stop_.store(true);
    if (thread_.joinable()) {
        thread_.join();
    }
    devices_.closeAll();
}

bool ShortcutWatcher::setActiveWindow(const std::string& window_class, const std::string& title) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    active_class_ = window_class;
    active_title_ = title;
    updateActiveShortcutFromClass();
    
    // If we are NOT currently showing shortcuts, we might need to update the background profile immediately
    // But usually HyprlandWatcher handles the normal switching.
    // We only need to care if we ARE showing shortcuts, to ensure the "restore" target is correct.
    
    // Re-apply mods to ensure logic stays consistent
    applyMaskForMods(mods_.load());
    
    return engaged_;
}

void ShortcutWatcher::runLoop() {
    updateActiveShortcutFromClass();
    applyMaskForMods(0);

    while (!stop_.load()) {
        // Events only matter for keeping libevdev's key state current; the
        // modifier mask is then read back from that state rather than tracked
        // by hand, so an unplugged keyboard or a release lost in a buffer
        // overflow cannot leave a modifier stuck "held" and the overlay up.
        devices_.poll([](const input_event&) {});
        int combined = 0;
        if (devices_.anyKeyDown(KEY_LEFTCTRL) || devices_.anyKeyDown(KEY_RIGHTCTRL)) combined |= 1;
        if (devices_.anyKeyDown(KEY_LEFTSHIFT) || devices_.anyKeyDown(KEY_RIGHTSHIFT)) combined |= 2;
        if (devices_.anyKeyDown(KEY_LEFTALT) || devices_.anyKeyDown(KEY_RIGHTALT)) combined |= 4;
        if (devices_.anyKeyDown(KEY_LEFTMETA) || devices_.anyKeyDown(KEY_RIGHTMETA)) combined |= 8;
        if (combined != mods_.load()) {
            mods_.store(combined);
            applyMaskForMods(combined);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
}

void ShortcutWatcher::updateActiveShortcutFromClass() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    // The runtime owns the class/title rules, so title-based shortcut
    // selection and hot reload both work without duplicating them here.
    std::string name = runtime_.shortcutForWindow(active_class_, active_title_);
    if (name.empty()) name = hypr_.default_shortcut;
    
    active_shortcut_name_ = name;
    
    // If overlay currently active, update its color immediately
    if (overlay_valid_ && engaged_) {
        auto sit = hypr_.shortcuts.find(active_shortcut_name_);
        if (sit != hypr_.shortcuts.end() && !sit->second.color.empty()) {
            runtime_.applyPresetParameter(overlay_index_, "color", sit->second.color);
        }
    }
}

void ShortcutWatcher::applyMaskForMods(int modmask) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (!overlay_valid_) return;

    // Calculate mask based on active shortcut profile + mods
    std::vector<bool> mask(key_count_, false);
    std::string used_profile;

    auto build_from = [&](const std::string& pname) -> bool {
        if (pname.empty()) return false;
        auto it = compiled_.find(pname);
        if (it == compiled_.end()) return false;
        auto jt = it->second.combos.find(modmask);
        if (jt == it->second.combos.end()) return false;
        for (auto idx : jt->second) {
            if (idx < mask.size()) mask[idx] = true;
        }
        used_profile = pname;
        return true;
    };

    bool found = build_from(active_shortcut_name_);
    if (!found && hypr_.default_shortcut != active_shortcut_name_) {
        found = build_from(hypr_.default_shortcut);
    }

    const bool has_any = std::any_of(mask.begin(), mask.end(), [](bool b){ return b; });

    if (modmask != 0 && has_any) {
        // === ENGAGE ===
        // overlayEngage saves the current profile and, while engaged, the
        // runtime stores every window-driven profile change so disengaging
        // reveals the profile of whatever window is focused *then*. It refuses
        // (returns false) while a game owns the display.
        if (!engaged_) {
            if (!runtime_.overlayEngage(overlay_index_)) {
                return;
            }
            engaged_ = true;
        }

        if (!used_profile.empty()) {
            auto sit = hypr_.shortcuts.find(used_profile);
            if (sit != hypr_.shortcuts.end() && !sit->second.color.empty()) {
                runtime_.applyPresetParameter(overlay_index_, "color", sit->second.color);
            }
        }

        // Show the keys bound under the held modifiers.
        runtime_.overlayUpdateMask(overlay_index_, mask);

    } else {
        // === DISENGAGE ===
        // The runtime reveals the current window's profile; nothing to compute
        // here.
        if (engaged_) {
            runtime_.overlayDisengage();
            engaged_ = false;
        }
    }
}

} // namespace kb::cfg