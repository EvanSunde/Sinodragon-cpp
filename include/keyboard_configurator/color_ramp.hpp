#pragma once

#include <vector>

#include "keyboard_configurator/types.hpp"

namespace kb::cfg {

// A palette as a smooth gradient, interpolated in OKLab.
//
// Mixing colours channel by channel in sRGB, as the effects used to, takes
// the straight line through the RGB cube: red to green passes through muddy
// olive, blue to yellow through grey, and every mix sags darker than either
// end. OKLab is built so straight lines are perceptually even, so a gradient
// keeps its saturation and its lightness steps evenly from one stop to the
// next. The ramp is baked into a 256-entry table once, so a lookup costs the
// same as the old per-pixel mix.
class ColorRamp {
public:
    ColorRamp() = default;
    explicit ColorRamp(const std::vector<RgbColor>& stops) { setStops(stops); }

    // Evenly spaced stops. One stop is a flat colour; none leaves it empty.
    void setStops(const std::vector<RgbColor>& stops);

    [[nodiscard]] bool empty() const noexcept { return lut_.empty(); }

    // t in [0, 1]; clamped.
    [[nodiscard]] RgbColor at(double t) const;

    // Perceptual mix of two colours, for one-off blends.
    [[nodiscard]] static RgbColor mix(RgbColor a, RgbColor b, double t);

private:
    std::vector<RgbColor> lut_;
};

// OKLCH: OKLab as lightness, chroma (colourfulness) and hue angle.
namespace oklch {

struct Lch {
    double L{0.0};  // 0 black .. 1 white
    double C{0.0};  // 0 grey .. ~0.37 most vivid sRGB
    double h{0.0};  // degrees
};

[[nodiscard]] Lch fromRgb(RgbColor color);

// The most colourful in-gamut colour at this lightness and hue, scaled by
// `share` (1 = as vivid as sRGB allows). How a pastel UI colour becomes one
// that reads as a colour on an LED rather than as off-white.
[[nodiscard]] RgbColor vivid(double lightness, double hue, double share = 1.0);

}  // namespace oklch

}  // namespace kb::cfg
