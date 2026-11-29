#pragma once

#include <chrono>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include <optional>

#include "keyboard_configurator/config_model.hpp"
#include "keyboard_configurator/device_transport.hpp"
#include "keyboard_configurator/keyboard_model.hpp"
#include "keyboard_configurator/preset_registry.hpp"
#include "keyboard_configurator/night_light.hpp"
#include "keyboard_configurator/types.hpp" // Ensure this exists or defines ParameterMap

namespace kb::cfg {

struct ShortcutProfileConfig {
    std::string color;
    std::unordered_map<int, std::vector<std::string>> combos;
};

// A window-title rule. Rules are evaluated in config order and the first
// match wins, which is why this is an ordered vector rather than a map.
// An [[apps.title_rules]] class: an exact window class, or a case-insensitive
// glob when it contains `*` ("*.exe", "steam_app_*").
[[nodiscard]] bool windowClassMatches(const std::string& pattern, const std::string& window_class);

struct TitleRule {
    std::string contains;       // matched case-insensitively against the title
    std::string window_class;   // optional: only apply within this class
    std::string profile;
    std::string shortcut;
};

struct HyprConfig {
    bool enabled{false};
    std::string events_socket;
    std::string window_source{"auto"};
    std::string default_profile;
    std::vector<TitleRule> title_rules;
    
    std::unordered_map<std::string, std::string> class_to_profile;
    
    // --- CHANGED: Deprecate the boolean vector, Add the Draw Order vector ---
    // std::unordered_map<std::string, std::vector<bool>> profile_enabled; // Old
    std::unordered_map<std::string, std::vector<std::size_t>> profile_draw_order; // NEW: Painter's List
    
    // Keep masks (they still apply per-layer)
    std::unordered_map<std::string, std::vector<std::vector<bool>>> profile_masks; 
    
    // Keep legacy enabled map for backward compatibility if needed
    std::unordered_map<std::string, std::vector<bool>> profile_enabled;

    int shortcuts_overlay_preset_index{-1};
    std::string default_shortcut;
    std::unordered_map<std::string, std::string> class_to_shortcut;
    std::unordered_map<std::string, ShortcutProfileConfig> shortcuts;
};

// [chroma]: frames from Razer Chroma SDK apps, served on the Chroma REST port.
struct ChromaConfig {
    // Serve the REST API at all. Changing it needs a restart.
    bool listen{true};
    // auto:  take the keyboard over while an app is sending frames
    // layer: never take over; frames show only where a profile has a chroma layer
    // off:   accept apps (so they keep running) but show nothing
    std::string mode{"auto"};
    int port{54235};
    // How long an app may go without a frame or heartbeat before it is
    // treated as gone and the keyboard handed back.
    std::chrono::milliseconds timeout{10000};
    // The built-in chroma layer auto mode shows, or -1.
    int preset_index{-1};
};

// [ui]: the configurator web UI that `sinoctl ui` opens.
struct UiConfig {
    bool enabled{true};
    int port{54236};  // loopback only; the next free port is used if taken
};

class Theme;

struct RuntimeConfig {
    KeyboardModel model;
    std::unique_ptr<DeviceTransport> transport;
    std::vector<std::unique_ptr<LightingPreset>> presets;
    std::vector<ParameterMap> preset_parameters;
    std::chrono::milliseconds frame_interval{std::chrono::milliseconds{33}};
    std::optional<std::uint16_t> interface_usage_page;
    std::optional<std::uint16_t> interface_usage;
    
    std::vector<std::vector<bool>> preset_masks;
    std::vector<bool> preset_enabled;
    std::vector<LayerStyle> preset_styles;

    // Master brightness as a percentage, 0-100.
    int brightness{100};

    // [device] reactive_frame_interval_ms: the frame interval used for a few
    // seconds after a keypress when a visible layer reacts to typing, so an
    // ambient frame_interval of 100 ms does not make reactions look choppy.
    // 0 turns the boost off.
    int reactive_frame_interval_ms{33};

    // [device] min_send_interval_ms: the shortest gap allowed between two
    // frames sent to the keyboard, whatever wakes the renderer. Cheap
    // keyboard controllers can stall or reset under back-to-back reports.
    int min_send_interval_ms{33};

    // [device] transition_ms: crossfade length when the profile changes
    // (window focus, `profile`, a hold expiring). 0 cuts instantly. The
    // shortcut overlay, games and Chroma always switch instantly.
    int transition_ms{350};

    // [device] color_balance and gamma: correction for the LEDs themselves,
    // applied only to what is sent to the keyboard. Cheap keyboards often
    // have a blue channel that swamps the others (white looks blue, purples
    // overpower), and drive LEDs linearly so mid tones look washed out.
    // color_balance scales R, G, B (0-1 each); gamma > 1 deepens mid tones.
    // Neutral by default: [1, 1, 1] and 1.0.
    double color_balance[3]{1.0, 1.0, 1.0};

    // [night]: warm and dim after sunset.
    NightConfig night;

    // [indicators]: state shown on the keyboard over any profile.
    struct Indicators {
        std::optional<RgbColor> caps_lock{RgbColor{255, 255, 255}};  // nullopt: off
        bool volume{true};
        RgbColor volume_color{80, 200, 255};
        std::vector<std::string> volume_keys{"F1", "F2", "F3", "F4", "F5", "F6",
                                             "F7", "F8", "F9", "F10", "F11", "F12"};
    } indicators;
    double gamma{1.0};

    // [device] config_watch_mode: start watching the config file immediately
    // rather than waiting for a `watch on` command.
    bool config_watch_mode{false};
    
    std::optional<HyprConfig> hypr;

    ChromaConfig chroma;

    // [theme]: where wallpaper colours came from (empty: the built-in
    // fallback), whether any layer uses them, and the LED colours derived
    // from them -- for `sinoctl theme` and for watching the file.
    std::string theme_source;
    bool theme_used{false};
    std::vector<std::pair<std::string, RgbColor>> theme_colors;
    // The theme itself, so the configurator resolves @tokens in live edits
    // and previews exactly as the loader does.
    std::shared_ptr<const Theme> theme;

    UiConfig ui;

    // Things the loader accepted but ignored (an unknown blend mode, a title
    // rule with nothing to match). Also printed; kept for the configurator.
    std::vector<std::string> warnings;
};

class ConfigLoader {
public:
    explicit ConfigLoader(const PresetRegistry& registry);
    // Reads `path` and merges every profiles.d/*.toml next to it (see
    // config_model.hpp). `overrides` stands in for files in profiles.d, so a
    // save can be checked with this exact code before it is written.
    [[nodiscard]] RuntimeConfig loadFromFile(const std::string& path,
                                             const configmodel::FileOverrides& overrides = {}) const;

    [[nodiscard]] const PresetRegistry& registry() const noexcept { return registry_; }

    // Overrides the config's transport, so --preview works against any config
    // without editing it.
    void forceTransport(std::string transport_id) { forced_transport_ = std::move(transport_id); }

private:
    const PresetRegistry& registry_;
    std::string forced_transport_;
};

}  // namespace kb::cfg