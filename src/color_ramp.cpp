#include "keyboard_configurator/color_ramp.hpp"

#include <algorithm>
#include <cmath>

namespace kb::cfg {

namespace {

struct Lab {
    double L, a, b;
};

double toLinear(std::uint8_t c) {
    const double v = c / 255.0;
    return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
}

std::uint8_t toSrgb(double v) {
    v = std::clamp(v, 0.0, 1.0);
    const double e = v <= 0.0031308 ? v * 12.92 : 1.055 * std::pow(v, 1.0 / 2.4) - 0.055;
    return static_cast<std::uint8_t>(std::lround(std::clamp(e, 0.0, 1.0) * 255.0));
}

// Björn Ottosson's OKLab, from linear sRGB.
Lab toLab(RgbColor c) {
    const double r = toLinear(c.r), g = toLinear(c.g), b = toLinear(c.b);
    const double l = std::cbrt(0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b);
    const double m = std::cbrt(0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b);
    const double s = std::cbrt(0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b);
    return {0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s,
            1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s,
            0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s};
}

RgbColor fromLab(const Lab& c) {
    const double l = std::pow(c.L + 0.3963377774 * c.a + 0.2158037573 * c.b, 3.0);
    const double m = std::pow(c.L - 0.1055613458 * c.a - 0.0638541728 * c.b, 3.0);
    const double s = std::pow(c.L - 0.0894841775 * c.a - 1.2914855480 * c.b, 3.0);
    return {toSrgb(4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s),
            toSrgb(-1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s),
            toSrgb(-0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s)};
}

// Linear-light RGB of an OKLab colour, unclamped (for gamut tests).
void labToLinear(const Lab& c, double& r, double& g, double& b) {
    const double l = std::pow(c.L + 0.3963377774 * c.a + 0.2158037573 * c.b, 3.0);
    const double m = std::pow(c.L - 0.1055613458 * c.a - 0.0638541728 * c.b, 3.0);
    const double s = std::pow(c.L - 0.0894841775 * c.a - 1.2914855480 * c.b, 3.0);
    r = 4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s;
    g = -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s;
    b = -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s;
}

RgbColor mixLab(const Lab& a, const Lab& b, double t) {
    return fromLab({a.L + (b.L - a.L) * t, a.a + (b.a - a.a) * t, a.b + (b.b - a.b) * t});
}

}  // namespace

void ColorRamp::setStops(const std::vector<RgbColor>& stops) {
    lut_.clear();
    if (stops.empty()) {
        return;
    }
    if (stops.size() == 1) {
        lut_.assign(256, stops.front());
        return;
    }
    std::vector<Lab> labs;
    labs.reserve(stops.size());
    for (const auto& s : stops) {
        labs.push_back(toLab(s));
    }
    lut_.resize(256);
    const double segments = static_cast<double>(stops.size() - 1);
    for (int i = 0; i < 256; ++i) {
        const double pos = i / 255.0 * segments;
        const auto i0 = std::min(static_cast<std::size_t>(pos), stops.size() - 2);
        lut_[static_cast<std::size_t>(i)] = mixLab(labs[i0], labs[i0 + 1], pos - static_cast<double>(i0));
    }
    // The ends are exactly the configured colours, not a round trip of them.
    lut_.front() = stops.front();
    lut_.back() = stops.back();
}

RgbColor ColorRamp::at(double t) const {
    if (lut_.empty()) {
        return {0, 0, 0};
    }
    const double clamped = std::clamp(t, 0.0, 1.0);
    return lut_[static_cast<std::size_t>(std::lround(clamped * 255.0))];
}

RgbColor ColorRamp::mix(RgbColor a, RgbColor b, double t) {
    return mixLab(toLab(a), toLab(b), std::clamp(t, 0.0, 1.0));
}

namespace oklch {

Lch fromRgb(RgbColor color) {
    const Lab lab = toLab(color);
    double h = std::atan2(lab.b, lab.a) * 180.0 / 3.14159265358979323846;
    if (h < 0.0) h += 360.0;
    return {lab.L, std::hypot(lab.a, lab.b), h};
}

RgbColor vivid(double lightness, double hue, double share) {
    const double L = std::clamp(lightness, 0.0, 1.0);
    const double rad = hue * 3.14159265358979323846 / 180.0;
    const double ca = std::cos(rad), cb = std::sin(rad);
    // Bisect for the largest chroma that stays inside sRGB at this L and hue.
    double lo = 0.0, hi = 0.4;
    for (int i = 0; i < 24; ++i) {
        const double mid = 0.5 * (lo + hi);
        double r = 0, g = 0, b = 0;
        labToLinear({L, mid * ca, mid * cb}, r, g, b);
        const double eps = 1e-6;
        const bool inside = r >= -eps && g >= -eps && b >= -eps && r <= 1 + eps && g <= 1 + eps &&
                            b <= 1 + eps;
        (inside ? lo : hi) = mid;
    }
    const double C = lo * std::clamp(share, 0.0, 1.0);
    return fromLab({L, C * ca, C * cb});
}

}  // namespace oklch

}  // namespace kb::cfg
