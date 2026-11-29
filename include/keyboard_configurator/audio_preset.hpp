#pragma once

#include <array>
#include <vector>

#include "keyboard_configurator/color_ramp.hpp"
#include "keyboard_configurator/premium_presets.hpp"

namespace kb::cfg {

// What's playing, as 16 frequency bands. One shared capture (parec on the
// default output's monitor, 16 kHz mono) runs only while a visualiser layer
// is being drawn and stops a few seconds after the last one goes; with none
// on screen it costs nothing.
class AudioSpectrum {
public:
    static constexpr int kBands = 16;
    struct Snapshot {
        std::array<double, kBands> bands{};  // 0..1, smoothed, bass first
        double bass{0.0};                    // 0..1, the low end alone
        bool live{false};                    // audio is being captured
    };

    // Keeps the capture alive and returns the latest analysis.
    static Snapshot sample();
};

// Spectrum bars up the 16 physical columns (with falling peak markers), or
// the whole board pulsing to the bass.
class AudioPreset : public LightingPreset {
public:
    std::string id() const override { return "audio"; }
    void configure(const ParameterMap& params) override;
    void render(const KeyboardModel& model, double time_seconds, KeyColorFrame& frame) override;
    [[nodiscard]] bool isAnimated() const noexcept override { return true; }
    [[nodiscard]] EffectSchema describe() const override;

private:
    BoardSpace board_;
    std::vector<RgbColor> colors_{{0, 60, 160}, {0, 200, 255}, {255, 60, 200}};
    ColorRamp ramp_{colors_};
    RgbColor background_{2, 2, 6};
    RgbColor peak_color_{255, 255, 255};
    std::string mode_{"bars"};
    double gain_{1.0};
    bool peaks_{true};
    std::array<double, AudioSpectrum::kBands> peak_{};
    double last_time_{-1.0};
};

}  // namespace kb::cfg
