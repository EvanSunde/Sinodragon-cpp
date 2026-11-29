#pragma once

#include <string>
#include <vector>

#include "keyboard_configurator/premium_presets.hpp"

namespace kb::cfg {

// The screen's colours, as a grid of cells (one per key column/row). One
// shared capture over wlr-screencopy (niri, sway, Hyprland), the protocol
// hourbright's helper uses, runs only while a screen layer is drawn and
// samples a few thousand points per frame rather than processing the image.
class ScreenColors {
public:
    struct Snapshot {
        int cols{0}, rows{0};
        std::vector<RgbColor> cells;  // row-major, top-left first
        bool live{false};
        std::string status;  // why it isn't live, for `describe`/logs
    };
    // Keeps the capture alive at `fps` on `output` ("" = the first screen)
    // and returns the latest grid.
    static Snapshot sample(int cols, int rows, double fps, const std::string& output);
    [[nodiscard]] static bool available();  // built with screencopy support
};

// Live screen ambience: each key takes the colour of the part of the screen
// above it ("mirror"), or the whole board glows with the screen's overall
// colour ("average"). Smoothed and saturation-lifted for LEDs.
class ScreenPreset : public LightingPreset {
public:
    std::string id() const override { return "screen"; }
    void configure(const ParameterMap& params) override;
    void render(const KeyboardModel& model, double time_seconds, KeyColorFrame& frame) override;
    [[nodiscard]] bool isAnimated() const noexcept override { return true; }
    [[nodiscard]] EffectSchema describe() const override;

private:
    BoardSpace board_;
    std::string mode_{"mirror"};
    std::string output_;
    double fps_{10.0};
    double saturation_{1.35};
    double smoothing_{0.15};
    double brightness_{1.0};
    RgbColor fallback_{4, 4, 8};
    std::vector<double> r_, g_, b_;
    double last_time_{-1.0};
};

}  // namespace kb::cfg
