#pragma once

#include <atomic>
#include <cstdint>
#include <vector>

#include "keyboard_configurator/effect_schema.hpp"
#include "keyboard_configurator/key_activity.hpp"
#include "keyboard_configurator/key_color_frame.hpp"
#include "keyboard_configurator/keyboard_model.hpp"
#include "keyboard_configurator/types.hpp"

namespace kb::cfg {

// Keypress light, shared by every effect that wants to react to typing.
//
// An effect owns one, forwards configure()/setKeyActivityProvider() to it,
// calls update() once per frame (which also hands back the new presses, for
// effects with a reaction of their own, like fire flaring up), and apply()
// after drawing its own pattern to add the light on top.
//
// Why it exists: the older effects reacted by warping their own pattern, which
// on a 6x16 board with a dark palette is often invisible, measured distance in
// a squashed, transposed coordinate space, and read presses through a time
// window that could miss or double them. This works in physical key units,
// sees each press exactly once, and adds light you can actually see.
//
// Config keys, the same for every effect:
//   reactive           true/false. Any reactive_* key implies true.
//   reactive_style     glow | ripple | splash | sparkle | none
//                      (none keeps only the effect's own reaction, if any)
//   reactive_color     auto (the effect's accent) | rainbow | "#RRGGBB"
//   reactive_size      reach in keys (glow radius, sparkle area, ring width)
//   reactive_speed     ring speed in keys per second
//   reactive_decay     seconds for the light to fade to about a third
//   reactive_intensity brightness, 0 (off) to 2
//   reactive_hold      true: a key stays lit while held down
class ReactiveFx {
public:
    enum class Style { None, Glow, Ripple, Splash, Sparkle };

    struct Defaults {
        bool enabled{true};
        Style style{Style::Glow};
        double size{1.3};
        double speed{9.0};
        double decay{0.45};
        double intensity{1.0};
        bool hold{true};
    };

    ReactiveFx();
    explicit ReactiveFx(Defaults defaults);

    void configure(const ParameterMap& params);

    // Adds the shared reaction settings to an effect's description, with this
    // effect's own defaults, in a "Reacting to typing" section. Entries the
    // effect listed under the same keys are replaced; its own remaining
    // keypress settings move to an "Own reaction" section.
    // `covered` names shared keys the effect already describes under its own
    // older names (reactive_ripple's wave_speed is reactive_speed), so they are
    // not offered twice.
    void extendSchema(EffectSchema& schema, const std::vector<std::string>& covered = {}) const;
    void attach(KeyActivityProviderPtr provider);

    [[nodiscard]] bool enabled() const noexcept { return enabled_; }
    [[nodiscard]] bool hasProvider() const noexcept { return provider_ != nullptr; }

    // Takes in presses since the last call and expires spent ones. Returns the
    // new presses (empty when disabled).
    std::vector<KeyActivityProvider::Event> update(const KeyboardModel& model);

    // Adds the light onto `frame` with a screen blend, so it brightens dark
    // and coloured backgrounds alike without clipping to flat white.
    // `accent` is what reactive_color = "auto" resolves to.
    void apply(KeyColorFrame& frame, RgbColor accent) const;

    // True while something is still fading or held; effects that are static
    // otherwise report this from isAnimated() so the renderer ticks only then.
    [[nodiscard]] bool active() const noexcept { return active_.load(); }

    // Keys held down as of the last update() (empty unless reactive_hold).
    [[nodiscard]] const std::vector<std::size_t>& held() const noexcept { return held_; }

    // Physical position of a key in key units (x across, y down).
    [[nodiscard]] bool position(std::size_t key, double& x, double& y) const;
    [[nodiscard]] int boardWidth() const noexcept { return board_w_; }
    [[nodiscard]] int boardHeight() const noexcept { return board_h_; }

    [[nodiscard]] double now() const;

    static Style parseStyle(const std::string& text, Style fallback);
    // Brightest colour of a palette, for effects whose accent is "the hot end".
    static RgbColor brightest(const std::vector<RgbColor>& palette, RgbColor fallback);

private:
    struct Impact {
        std::size_t key{0};
        double born{0.0};
        std::uint64_t sequence{0};
    };
    enum class ColorMode { Auto, Rainbow, Fixed };

    void buildGeometry(const KeyboardModel& model);
    [[nodiscard]] double lifetime() const;
    [[nodiscard]] RgbColor impactColor(const Impact& impact, RgbColor accent) const;

    Defaults defaults_;
    bool enabled_{true};
    Style style_{Style::Glow};
    ColorMode color_mode_{ColorMode::Auto};
    RgbColor fixed_color_{255, 255, 255};
    double size_{1.3};
    double speed_{9.0};
    double decay_{0.45};
    double intensity_{1.0};
    bool hold_{true};

    KeyActivityProviderPtr provider_;
    std::uint64_t cursor_{0};
    std::vector<Impact> impacts_;
    std::vector<std::size_t> held_;
    std::atomic<bool> active_{false};

    std::size_t geometry_keys_{0};
    int board_w_{0};
    int board_h_{0};
    std::vector<double> xs_;
    std::vector<double> ys_;
    std::vector<bool> placed_;
};

}  // namespace kb::cfg
