#pragma once

#include <ctime>
#include <optional>
#include <string>

namespace kb::cfg {

// [night]: the keyboard warms and dims after sunset, like a night light --
// toward candle amber, never toward the cold blue a lot of RGB software uses.
struct NightConfig {
    std::string mode{"off"};    // off | auto (follow the sun) | on (always)
    double temperature{3200.0}; // white point at full night, kelvin (1500-6500)
    double dim{0.8};            // brightness at full night, 0.2-1
    double fade_minutes{45.0};  // how long dusk and dawn take
    std::optional<double> latitude, longitude;
};

class NightLight {
public:
    void configure(const NightConfig& config);
    [[nodiscard]] const NightConfig& config() const noexcept { return config_; }

    // 0 in daylight, 1 at night, in between at dusk and dawn.
    [[nodiscard]] double strength(std::time_t now) const;

    // Channel multipliers (each 0-1) for a given strength: the warm white
    // point blended in by `strength`, times the dimming.
    void multipliers(double strength, double out[3]) const;

    // Today's sunrise and sunset, local epoch seconds; false without a
    // location (then fixed hours, 06:30 and 18:30, are used).
    bool sunTimes(std::time_t now, std::time_t& sunrise, std::time_t& sunset) const;

    // "night 63%, sunset 17:42 (location from hourbright)" for `status`.
    [[nodiscard]] std::string describe(std::time_t now) const;

    // A blackbody white point as RGB, normalised so the strongest channel is 1.
    static void kelvinToRgb(double kelvin, double out[3]);

private:
    NightConfig config_;
    std::optional<double> lat_, lon_;
    std::string location_source_;
};

}  // namespace kb::cfg
