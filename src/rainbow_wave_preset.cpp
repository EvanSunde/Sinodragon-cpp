#include "keyboard_configurator/rainbow_wave_preset.hpp"

#include "keyboard_configurator/game_preset.hpp"

#include <algorithm>
#include <cmath>

namespace kb::cfg {

namespace {
RgbColor hsvToRgb(double h, double s, double v) {
    double c = v * s;
    double x = c * (1 - std::fabs(std::fmod(h / 60.0, 2) - 1));
    double m = v - c;

    double r = 0;
    double g = 0;
    double b = 0;

    if (h < 60) {
        r = c;
        g = x;
    } else if (h < 120) {
        r = x;
        g = c;
    } else if (h < 180) {
        g = c;
        b = x;
    } else if (h < 240) {
        g = x;
        b = c;
    } else if (h < 300) {
        r = x;
        b = c;
    } else {
        r = c;
        b = x;
    }

    return {
        static_cast<std::uint8_t>(std::lround(std::clamp((r + m) * 255.0, 0.0, 255.0))),
        static_cast<std::uint8_t>(std::lround(std::clamp((g + m) * 255.0, 0.0, 255.0))),
        static_cast<std::uint8_t>(std::lround(std::clamp((b + m) * 255.0, 0.0, 255.0)))
    };
}
}  // namespace

std::string RainbowWavePreset::id() const {
    return "rainbow_wave";
}

void RainbowWavePreset::configure(const ParameterMap& params) {
    fx_.configure(params);
    if (auto it = params.find("speed"); it != params.end()) {
        speed_ = std::stod(it->second);
    }
    if (auto it = params.find("scale"); it != params.end()) {
        scale_ = std::stod(it->second);
    }
    if (auto it = params.find("saturation"); it != params.end()) {
        saturation_ = std::stod(it->second);
    }
    if (auto it = params.find("value"); it != params.end()) {
        value_ = std::stod(it->second);
    }
    if (auto it = params.find("tint"); it != params.end()) {
        // parse #RRGGBB
        const std::string& v = it->second;
        if (v.size() == 7 && v[0] == '#') {
            auto hex = [](char c)->int{ if(c>='0'&&c<='9') return c-'0'; c=static_cast<char>(std::toupper(static_cast<unsigned char>(c))); if(c>='A'&&c<='F') return 10+(c-'A'); return 0; };
            tint_.r = static_cast<std::uint8_t>((hex(v[1])<<4)|hex(v[2]));
            tint_.g = static_cast<std::uint8_t>((hex(v[3])<<4)|hex(v[4]));
            tint_.b = static_cast<std::uint8_t>((hex(v[5])<<4)|hex(v[6]));
            use_tint_ = true;
        }
    }
    if (auto it = params.find("tint_mix"); it != params.end()) {
        use_tint_ = true;
        try {
            tint_mix_ = std::stod(it->second);
        } catch (...) {
            tint_mix_ = 0.5;
        }
        if (tint_mix_ < 0.0) tint_mix_ = 0.0;
        if (tint_mix_ > 1.0) tint_mix_ = 1.0;
    }
    if (auto it = params.find("angle"); it != params.end()) {
        try {
            angle_ = std::stod(it->second);
        } catch (...) {
        }
    }
    proj_.clear();  // rebuilt with the new angle on the next frame
}

EffectSchema RainbowWavePreset::describe() const {
    EffectSchema described{
        "Rainbow wave",
        "ambient",
        "A full-saturation rainbow that cycles continuously along the keys, optionally washed "
        "towards one colour.",
        {
            schema::real("speed", -2.0, 2.0, 0.05, 0.5,
                         "How many times per second each key runs through the whole rainbow. "
                         "Higher = faster cycling; negative values send the wave the other way."),
            schema::real("scale", 0.0, 0.5, 0.01, 0.15,
                         "Hue cycles per key along the wave, measured on the physical board. "
                         "Higher = narrower bands with several rainbows across the board; 0 = every "
                         "key the same colour, changing in unison."),
            schema::real("angle", -180.0, 180.0, 5.0, 0.0,
                         "Direction the wave travels, in degrees. 0 runs left to right, 90 top to "
                         "bottom, 45 diagonally; negative angles go the other way round."),
            schema::real("saturation", 0.0, 1.0, 0.01, 1.0,
                         "How vivid the colours are. Lower = paler pastels; 0 = plain white."),
            schema::real("value", 0.0, 1.0, 0.01, 1.0,
                         "Brightness of the rainbow. Lower = dimmer; 0 = off."),
            schema::color("tint", "#000000",
                          "Blends every key towards this colour, giving the rainbow an overall "
                          "cast. Leave unset for a pure rainbow.")
                .opt(),
            schema::real("tint_mix", 0.0, 1.0, 0.01, 0.5,
                         "How strongly the tint colour takes over. 0 = pure rainbow, 1 = solid "
                         "tint. Setting this without a tint blends towards black, which simply "
                         "dims the rainbow.")
                .opt(),
        },
    };
    fx_.extendSchema(described);
    return described;
}

void RainbowWavePreset::render(const KeyboardModel& model,
                               double time_seconds,
                               KeyColorFrame& frame) {
    fx_.update(model);

    const auto total = model.keyCount();
    if (frame.size() != total) {
        frame.resize(total);
    }

    if (proj_.size() != total) {
        // Distance along the wave direction, in keys. The hue used to follow
        // the key's packet index, which on this board runs down each physical
        // column in turn -- a sawtooth of colour, not a wave.
        const KeyPositions positions = physicalKeyPositions(model);
        const double rad = angle_ * 3.14159265358979323846 / 180.0;
        // Snap the float noise off exact angles (cos 90 deg is 6e-17, not 0).
        auto snap = [](double v) { return std::fabs(v) < 1e-9 ? 0.0 : v; };
        const double ux = snap(std::cos(rad));
        const double uy = snap(std::sin(rad));
        proj_.assign(total, 0.0);
        for (std::size_t k = 0; k < total; ++k) {
            proj_[k] = (positions.x[k] * ux + positions.y[k] * uy) * positions.keys_across;
        }
    }

    for (std::size_t idx = 0; idx < total; ++idx) {
        double phase = (proj_[idx] * scale_ - time_seconds * speed_) * 360.0;
        phase = std::fmod(phase, 360.0);
        if (phase < 0) {
            phase += 360.0;
        }
        RgbColor c = hsvToRgb(phase, std::clamp(saturation_, 0.0, 1.0), std::clamp(value_, 0.0, 1.0));
        if (use_tint_) {
            auto mix = [&](std::uint8_t a, std::uint8_t b) {
                int v = static_cast<int>(std::lround(a * (1.0 - tint_mix_) + b * tint_mix_));
                return static_cast<std::uint8_t>(std::clamp(v, 0, 255));
            };
            c.r = mix(c.r, tint_.r);
            c.g = mix(c.g, tint_.g);
            c.b = mix(c.b, tint_.b);
        }
        frame.setColor(idx, c);
    }

    fx_.apply(frame, RgbColor{255, 255, 255});
}

void RainbowWavePreset::setKeyActivityProvider(KeyActivityProviderPtr provider) {
    fx_.attach(std::move(provider));
}

}  // namespace kb::cfg
