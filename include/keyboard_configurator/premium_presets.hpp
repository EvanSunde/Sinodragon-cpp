#pragma once

// Aurora, Pacifica, Breathing, Metaballs, Flow and Web: designs drawn on the
// physical board with perceptual (OKLab) colour. They take wallpaper colours
// through `theme = true` and keypress reactions through the shared reactive_*
// settings like every other effect.

#include <atomic>
#include <cstdint>
#include <random>
#include <vector>

#include "keyboard_configurator/color_ramp.hpp"
#include "keyboard_configurator/game_preset.hpp"
#include "keyboard_configurator/preset.hpp"
#include "keyboard_configurator/reactive_fx.hpp"

namespace kb::cfg {

// Physical key positions in key units, rebuilt when the layout changes.
struct BoardSpace {
    std::vector<double> x, y;  // keys from the left, rows from the top
    double width{16.0}, height{6.0};
    std::size_t keys{0};
    void ensure(const KeyboardModel& model);
};

// Curtains of light drifting across the board, bright along their lower edge
// with fine vertical rays, the top tinted with a second hue.
class AuroraPreset : public LightingPreset {
public:
    std::string id() const override { return "aurora"; }
    void configure(const ParameterMap& params) override;
    void render(const KeyboardModel& model, double time_seconds, KeyColorFrame& frame) override;
    [[nodiscard]] bool isAnimated() const noexcept override { return true; }
    [[nodiscard]] bool reactsToKeys() const noexcept override { return fx_.enabled(); }
    void setKeyActivityProvider(KeyActivityProviderPtr provider) override { fx_.attach(std::move(provider)); }
    [[nodiscard]] EffectSchema describe() const override;

private:
    ReactiveFx fx_{ReactiveFx::Defaults{true, ReactiveFx::Style::Glow, 1.4, 9.0, 0.6, 0.8, true}};
    BoardSpace board_;
    ColorRamp ramp_{{RgbColor{2, 6, 17}, RgbColor{10, 61, 58}, RgbColor{25, 230, 140}}};
    std::vector<RgbColor> colors_{{2, 6, 17}, {10, 61, 58}, {25, 230, 140}};
    RgbColor crown_{122, 92, 255};
    double speed_{0.35};
    double width_{2.2};
    double brightness_{1.5};
    int curtains_{3};
};

// Layered ocean swells with whitecaps where they cross (after Mark
// Kriegsman's FastLED "Pacifica").
class PacificaPreset : public LightingPreset {
public:
    std::string id() const override { return "pacifica"; }
    void configure(const ParameterMap& params) override;
    void render(const KeyboardModel& model, double time_seconds, KeyColorFrame& frame) override;
    [[nodiscard]] bool isAnimated() const noexcept override { return true; }
    [[nodiscard]] bool reactsToKeys() const noexcept override { return fx_.enabled(); }
    void setKeyActivityProvider(KeyActivityProviderPtr provider) override { fx_.attach(std::move(provider)); }
    [[nodiscard]] EffectSchema describe() const override;

private:
    ReactiveFx fx_{ReactiveFx::Defaults{true, ReactiveFx::Style::Ripple, 1.0, 8.0, 0.7, 0.7, false}};
    BoardSpace board_;
    std::vector<RgbColor> colors_{{0, 10, 20}, {0, 40, 77}, {10, 90, 160}, {26, 166, 200}};
    ColorRamp ramp_{colors_};
    RgbColor whitecap_{200, 240, 255};
    double speed_{0.6};
    double caps_{0.5};
};

// The classic pulse, done properly: Apple's exp(sin) breathing curve, dimmed
// in perceptual lightness, never fully off, sweeping gently across the board,
// and changing colour only while dim.
class BreathingPreset : public LightingPreset {
public:
    std::string id() const override { return "breathing"; }
    void configure(const ParameterMap& params) override;
    void render(const KeyboardModel& model, double time_seconds, KeyColorFrame& frame) override;
    [[nodiscard]] bool isAnimated() const noexcept override { return true; }
    [[nodiscard]] bool reactsToKeys() const noexcept override { return fx_.enabled(); }
    void setKeyActivityProvider(KeyActivityProviderPtr provider) override { fx_.attach(std::move(provider)); }
    [[nodiscard]] EffectSchema describe() const override;

    // The curve itself, 0..1 over one breath, for tests: 0 at the start, 1 at
    // the middle.
    [[nodiscard]] static double curve(double phase);

private:
    ReactiveFx fx_{ReactiveFx::Defaults{false, ReactiveFx::Style::Glow, 1.2, 9.0, 0.45, 1.0, true}};
    BoardSpace board_;
    std::vector<RgbColor> colors_{{58, 160, 255}};
    double rate_{9.0};    // breaths per minute
    double floor_{0.2};   // never fully off (perceived lightness)
    double sweep_{0.25};  // phase lag across the board, in breaths
};

// Soft lava-lamp blobs that drift, merge and split, each its own colour.
class MetaballsPreset : public LightingPreset {
public:
    std::string id() const override { return "metaballs"; }
    void configure(const ParameterMap& params) override;
    void render(const KeyboardModel& model, double time_seconds, KeyColorFrame& frame) override;
    [[nodiscard]] bool isAnimated() const noexcept override { return true; }
    [[nodiscard]] bool reactsToKeys() const noexcept override { return fx_.enabled(); }
    void setKeyActivityProvider(KeyActivityProviderPtr provider) override { fx_.attach(std::move(provider)); }
    [[nodiscard]] EffectSchema describe() const override;

private:
    ReactiveFx fx_{ReactiveFx::Defaults{true, ReactiveFx::Style::Splash, 1.2, 9.0, 0.5, 0.8, true}};
    BoardSpace board_;
    std::vector<RgbColor> colors_{{255, 80, 40}, {255, 170, 30}, {220, 40, 120}};
    RgbColor background_{8, 2, 6};
    int count_{4};
    double speed_{0.5};
    double size_{2.0};
};

// Glowing particles drifting along an invisible current, leaving short
// trails. A keypress releases a burst of them from the key.
class FlowPreset : public LightingPreset {
public:
    std::string id() const override { return "flow"; }
    void configure(const ParameterMap& params) override;
    void render(const KeyboardModel& model, double time_seconds, KeyColorFrame& frame) override;
    [[nodiscard]] bool isAnimated() const noexcept override { return true; }
    [[nodiscard]] bool reactsToKeys() const noexcept override { return fx_.enabled(); }
    void setKeyActivityProvider(KeyActivityProviderPtr provider) override { fx_.attach(std::move(provider)); }
    [[nodiscard]] EffectSchema describe() const override;

private:
    struct Particle {
        double x, y, age, life;
        std::size_t color;
    };
    void spawn(Particle& p, double x, double y, bool anywhere);

    ReactiveFx fx_{ReactiveFx::Defaults{true, ReactiveFx::Style::None, 1.0, 9.0, 0.4, 1.0, false}};
    BoardSpace board_;
    GameBoard grid_;
    std::vector<Particle> particles_;
    std::vector<double> trail_r_, trail_g_, trail_b_;
    std::vector<RgbColor> colors_{{80, 200, 255}, {140, 120, 255}, {220, 240, 255}};
    RgbColor background_{2, 4, 10};
    int count_{24};
    double speed_{3.0};
    double trail_{0.6};
    double last_time_{-1.0};
    std::mt19937 rng_{0x5eed};
};

// Press a key and strands of web shoot in from several random directions to
// meet at it; hold the key and the web stays, with cross-threads spun between
// the strands; let go and it fades. Every held key gets its own web.
class WebPreset : public LightingPreset {
public:
    std::string id() const override { return "web"; }
    void configure(const ParameterMap& params) override;
    void render(const KeyboardModel& model, double time_seconds, KeyColorFrame& frame) override;
    [[nodiscard]] bool isAnimated() const noexcept override { return active_.load(); }
    [[nodiscard]] bool reactsToKeys() const noexcept override { return fx_.enabled(); }
    void setKeyActivityProvider(KeyActivityProviderPtr provider) override { fx_.attach(std::move(provider)); }
    [[nodiscard]] EffectSchema describe() const override;

    [[nodiscard]] std::size_t webCount() const noexcept { return webs_.size(); }

private:
    struct Strand {
        double angle, length, curve;
    };
    struct Web {
        std::size_t key;
        double kx, ky;
        double born;
        double released{-1.0};
        double seed;
        std::vector<Strand> strands;
    };

    // Style None: ReactiveFx supplies the presses and held keys; the web is
    // the reaction.
    ReactiveFx fx_{ReactiveFx::Defaults{true, ReactiveFx::Style::None, 1.0, 9.0, 0.4, 1.0, true}};
    BoardSpace board_;
    GameBoard grid_;
    std::vector<Web> webs_;
    std::atomic<bool> active_{false};
    RgbColor color_{210, 225, 255};
    RgbColor core_{255, 120, 60};
    RgbColor background_{0, 0, 0};
    int min_strands_{4};
    int max_strands_{7};
    double travel_{0.35};
    double decay_{0.8};
    double reach_{4.5};
    bool rings_{true};
    std::mt19937 rng_{0xC0B};
};

}  // namespace kb::cfg
