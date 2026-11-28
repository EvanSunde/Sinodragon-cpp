#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "keyboard_configurator/boot_clock.hpp"
#include "keyboard_configurator/chroma_state.hpp"
#include "keyboard_configurator/config_loader.hpp"
#include "keyboard_configurator/effect_engine.hpp"
#include "keyboard_configurator/key_activity.hpp"
#include "keyboard_configurator/keyboard_model.hpp"
#include "keyboard_configurator/system_state.hpp"

namespace kb::cfg {

// Owns the device, the engine and the one render thread, and is the single
// place commands are dispatched from. Every frontend -- the interactive CLI,
// the control socket, the window watchers -- drives the daemon through this
// object, so there is exactly one lock protecting the engine and exactly one
// thread touching the device.
//
// Locking rules, in order:
//   1. loop_mutex_ may be taken before engine_mutex_ (the render thread does).
//   2. engine_mutex_ must never be held while taking loop_mutex_.
// wake() takes no lock at all, so callers holding engine_mutex_ can never
// deadlock against the render thread.
class ConfigLoader;

class Runtime {
public:
    Runtime(RuntimeConfig config, std::string config_path, const ConfigLoader& loader);
    ~Runtime();

    Runtime(const Runtime&) = delete;
    Runtime& operator=(const Runtime&) = delete;

    // Opens the device with exponential backoff. False means every attempt failed.
    bool connect();

    // Starts the render thread and applies the default profile so the keyboard
    // lights up immediately instead of waiting for the first window event.
    void start();
    void stop();

    // Pushes a single all-black frame. Used on shutdown so the keyboard does not
    // keep displaying whatever was on it when the daemon died.
    void blank();

    // Runs one command line and returns the reply. Safe from any thread.
    std::string execute(const std::string& line);

    [[nodiscard]] const KeyboardModel& model() const noexcept { return model_; }
    [[nodiscard]] KeyActivityProviderPtr keyActivity() const noexcept { return key_activity_; }
    [[nodiscard]] SystemStatePtr systemState() const noexcept { return system_state_; }
    [[nodiscard]] ChromaStatePtr chromaState() const noexcept { return chroma_state_; }
    [[nodiscard]] ChromaConfig chromaConfig() const;
    // Returns a copy, not a reference: reload() replaces hypr_ under the
    // engine lock, so handing out a reference would let a caller read it
    // while the config watcher is rewriting it.
    [[nodiscard]] std::optional<HyprConfig> hyprConfig() const;
    [[nodiscard]] std::size_t presetCount() const;
    [[nodiscard]] bool shouldQuit() const noexcept { return quit_requested_.load(); }
    [[nodiscard]] bool configChanged() const noexcept { return config_changed_.load(); }
    [[nodiscard]] const std::string& configPath() const noexcept { return config_path_; }

    void requestQuit();

    // Reloads the config in place: presets, masks, styles, profiles, shortcuts
    // and brightness are all swapped without dropping the device handle or
    // restarting the watchers. Returns a human-readable result. If the [device]
    // section changed in a way that needs a new handle, this flags a restart
    // instead and configChanged() becomes true.
    std::string reload();

    // Notified after a successful reload so long-lived watchers can pick up the
    // new shortcut tables rather than holding a stale copy.
    void setConfigObserver(std::function<void(const HyprConfig&)> observer);

    // --- Applied by the window and shortcut watchers ---
    // Resolves a focused window to its profile using the *current* config, so
    // a reload takes effect on the next window switch with no other plumbing.
    // Title rules are checked before class mappings.
    void activateProfileForWindow(const std::string& window_class, const std::string& title = {});

    // The shortcut set that should be active for this window, or empty.
    [[nodiscard]] std::string shortcutForWindow(const std::string& window_class,
                                                const std::string& title) const;
    void activateProfile(const std::string& profile);
    void setDrawList(const std::vector<std::size_t>& list);
    void applyPresetMasks(const std::vector<std::vector<bool>>& masks);
    void applyPresetMask(std::size_t index, const std::vector<bool>& mask);
    void applyPresetParameter(std::size_t index, const std::string& key, const std::string& value);
    void refreshRender();

    // --- Shortcut overlay (a modifier is held) ---
    // The overlay is a transient layer on top of whatever profile is showing.
    // It uses the same saved-base mechanism as a running game: engaging saves
    // the current profile, and while it is up every base-profile change made by
    // the window watchers is stored rather than shown -- so disengaging always
    // reveals the profile of the *current* window, no matter the event order.
    // overlayEngage returns false (and shows nothing) while a game is running.
    bool overlayEngage(std::size_t preset_index);
    void overlayUpdateMask(std::size_t preset_index, const std::vector<bool>& mask);
    void overlayDisengage();

    void startConfigWatch();
    void stopConfigWatch();

    // --- Chroma SDK apps (called from ChromaServer's thread) ---
    // A frame arrived. In auto mode this takes the keyboard over -- the same
    // save-and-restore a running game uses -- unless a game already owns it or
    // the profile showing has its own chroma layer. Either way it wakes the
    // render loop, which is the only reason a non-animated chroma layer draws.
    void chromaFrame();
    // The last app sending frames went away: hand the keyboard back.
    void chromaIdle();

private:
    void renderLoop();
    // False when the device did not take the frame (unplugged, resetting).
    // `force` sends even when the frame matches the last one sent.
    bool renderAndPush(double time_seconds, bool force = false);

    // Nudges the render thread. Takes no lock so it is safe to call from
    // anywhere, including while engine_mutex_ is held.
    void wake();

    // `fade` crossfades from what is on the keyboard now, when the profile
    // actually changes and nothing (game, overlay, Chroma) owns the display.
    bool applyProfileLocked(const std::string& profile, bool fade = false);
    void beginTransitionLocked();
    std::string describeStatus();
    std::string describePresets();
    std::string describeProfiles();

    std::string cmdProfile(const std::string& args);

    // Reverts a `profile <name> for <duration>` hold once it expires. Called
    // from the render loop, which already ticks often enough.
    void expireTemporaryProfileIfDue();
    std::string cmdToggle(const std::string& arg);
    std::string cmdSet(const std::string& args);
    std::string cmdFrame(const std::string& arg);
    std::string cmdWatch(const std::string& arg);
    std::string cmdBrightness(const std::string& arg);
    std::string cmdReload();
    std::string cmdMetric(const std::string& args);
    std::string cmdState(const std::string& args);
    std::string cmdGame(const std::string& args);
    std::string cmdComplete(const std::string& args);
    std::string cmdPomodoro(const std::string& args);
    std::string cmdChroma(const std::string& args);
    std::string describeChroma();
    std::string listGames();

    // A running game owns the whole keyboard; these save and restore the
    // composition it interrupted.
    void applyGameOverrideLocked(std::size_t game_index);
    void clearGameOverrideLocked();

    // Locked halves of the overlay API, so callers already holding the engine
    // mutex (e.g. cmdGame) can reuse them without re-locking.
    void overlayDisengageLocked();

    // A Chroma app owns the display, like a game does, while it sends frames.
    void applyChromaOverrideLocked();
    void clearChromaOverrideLocked();
    // Engages the takeover if auto mode and the current state allow it.
    void maybeEngageChromaLocked();
    // True when the profile underneath any override already draws a chroma
    // layer of its own, so taking over would only hide the rest of it.
    [[nodiscard]] bool chromaLayerInBaseLocked() const;

    // True while a game, the shortcut overlay or a Chroma app owns the
    // display, i.e. while base-profile changes must be stored for later rather
    // than shown now.
    [[nodiscard]] bool baseOverriddenLocked() const {
        return game_override_active_ || overlay_active_ || chroma_override_active_;
    }

    // Reports whether a freshly loaded config still describes the device we
    // already have open.
    [[nodiscard]] static bool deviceSectionMatches(const KeyboardModel& current,
                                                   const KeyboardModel& fresh);

    KeyboardModel model_;
    std::unique_ptr<DeviceTransport> transport_;
    const ConfigLoader& loader_;
    EffectEngine engine_;
    KeyActivityProviderPtr key_activity_;
    SystemStatePtr system_state_;
    ChromaStatePtr chroma_state_;
    ChromaConfig chroma_config_;

    std::string config_path_;
    std::vector<ParameterMap> preset_parameters_;
    std::optional<HyprConfig> hypr_;

    mutable std::mutex engine_mutex_;

    // Render loop.
    std::mutex loop_mutex_;
    std::condition_variable loop_cv_;
    std::thread render_thread_;
    std::atomic<bool> stop_{true};
    std::atomic<bool> dirty_{true};
    std::atomic<int> frame_interval_ms_{33};
    std::atomic<int> reactive_frame_interval_ms_{33};
    std::atomic<int> min_send_interval_ms_{33};
    std::atomic<int> transition_ms_{350};
    // Crossfade state; guarded by engine_mutex_. last_output_ is what was
    // last sent, fade_from_ the snapshot the current fade starts from.
    KeyColorFrame last_output_;
    KeyColorFrame fade_from_;
    std::chrono::steady_clock::time_point fade_start_{};
    bool fade_active_{false};
    // The last payload the device accepted; an identical frame is not resent.
    // Render thread only.
    std::vector<std::uint8_t> last_payload_;
    bool last_send_ok_{false};
    // Master brightness, 0-100, applied when the frame is encoded.
    std::atomic<int> brightness_{100};
    std::chrono::steady_clock::time_point start_time_;

    std::atomic<bool> quit_requested_{false};

    std::function<void(const HyprConfig&)> config_observer_;
    std::mutex reload_mutex_;

    // Config watching.
    std::thread config_watch_thread_;
    bool watch_config_on_start_{false};
    std::atomic<bool> config_watch_enabled_{false};
    std::atomic<bool> config_changed_{false};

    // Current composition, so overrides can be undone.
    std::string active_profile_;

    // `profile <name> for 30s`: hold this profile, ignore window-driven
    // switches (they only update where we revert to), then go back.
    bool temporary_profile_active_{false};
    std::string revert_profile_;
    // Boot time, so a hold counts time spent suspended: "for 1h" means an hour
    // on the clock on the wall, not an hour of the machine being awake.
    BootClock::time_point temporary_profile_expiry_{};
    std::vector<std::size_t> current_draw_list_;
    std::vector<std::vector<bool>> current_masks_;

    // A game, the shortcut overlay and a Chroma app are mutually exclusive
    // owners of the display; all save the interrupted profile into the same
    // slot below. A game outranks a Chroma app, which outranks the overlay --
    // in a game you hold Shift constantly, and the overlay would flicker.
    bool game_override_active_{false};
    bool overlay_active_{false};
    bool chroma_override_active_{false};
    std::string active_game_;
    std::vector<std::size_t> saved_draw_list_;
    std::vector<std::vector<bool>> saved_masks_;
    bool saved_state_valid_{false};
};

}  // namespace kb::cfg
