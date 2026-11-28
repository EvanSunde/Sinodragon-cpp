#include "keyboard_configurator/star_matrix_preset.hpp"

#include <algorithm>
#include <cmath>
#include <cctype>

namespace kb::cfg {

namespace {
inline RgbColor parseHexColor(const std::string& value) {
    if (value.size() != 7 || value.front() != '#') {
        return {255, 255, 255};
    }
    auto hexToComponent = [](char hi, char lo) -> std::uint8_t {
        auto hexValue = [](char ch) -> int {
            if (ch >= '0' && ch <= '9') return ch - '0';
            char upper = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
            if (upper >= 'A' && upper <= 'F') return 10 + (upper - 'A');
            return 0;
        };
        return static_cast<std::uint8_t>((hexValue(hi) << 4) | hexValue(lo));
    };
    return {
        hexToComponent(value[1], value[2]),
        hexToComponent(value[3], value[4]),
        hexToComponent(value[5], value[6])
    };
}

inline std::uint8_t mix8(std::uint8_t a, std::uint8_t b, double t) {
    t = std::clamp(t, 0.0, 1.0);
    return static_cast<std::uint8_t>(std::clamp<int>(static_cast<int>(std::lround(a + (b - a) * t)), 0, 255));
}
} // namespace

StarMatrixPreset::StarMatrixPreset() = default;

std::string StarMatrixPreset::id() const { return "star_matrix"; }

void StarMatrixPreset::configure(const ParameterMap& params) {
    fx_.configure(params);
    if (auto it = params.find("star"); it != params.end()) {
        star_color_ = parseHexColor(it->second);
    }
    if (auto it = params.find("background"); it != params.end()) {
        background_ = parseHexColor(it->second);
    }
    if (auto it = params.find("density"); it != params.end()) {
        density_ = std::clamp(std::stod(it->second), 0.0, 1.0);
    }
    if (auto it = params.find("speed"); it != params.end()) {
        speed_ = std::max(0.0, std::stod(it->second));
    }
}

EffectSchema StarMatrixPreset::describe() const {
    EffectSchema described{
        "Star field",
        "ambient",
        "Keys softly fade in and out like twinkling stars against a dark background.",
        {
            schema::color("star", "#FFFFFF",
                          "Colour of a star at full brightness. Stars fade in from the background "
                          "colour to this and back."),
            schema::color("background", "#000000",
                          "The colour of keys between twinkles. A very dark tint makes the stars "
                          "stand out while keeping the board readable."),
            schema::real("density", 0.0, 1.0, 0.01, 0.15,
                         "Share of keys lit at any moment. Higher = a busier sky; 1 = every key "
                         "glows and gently pulses."),
            schema::real("speed", 0.0, 5.0, 0.05, 1.5,
                         "How often stars flare. Higher = quick, lively sparkling; lower = slow, "
                         "calm fades; 0 freezes the pattern."),
        },
    };
    fx_.extendSchema(described);
    return described;
}

std::uint32_t StarMatrixPreset::hash32(std::uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352dU;
    x ^= x >> 15;
    x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}

void StarMatrixPreset::render(const KeyboardModel& model,
                              double time_seconds,
                              KeyColorFrame& frame) {
    fx_.update(model);

    const auto total = model.keyCount();
    if (frame.size() != total) {
        frame.resize(total);
    }

    // A starfield, not a breathing grid. Each key's timeline is cut into
    // slots (one per 1/speed seconds, staggered per key); in each slot a star
    // may appear at a random moment, flare up in a few frames, fade slowly,
    // with its own peak brightness. Everything comes from hashing (key, slot),
    // so it needs no state and looks the same at 10 or 30 fps. The previous
    // version gave every key the same sine at a different phase, which read
    // as the whole board pulsing.
    const double rate = std::max(0.01, speed_);
    // Chance a slot has a star, set so that about `density` of the keys are
    // visibly lit at any moment (a star is visible for ~0.4 of a slot).
    const double chance = std::clamp(density_ * 2.5, 0.0, 1.0);

    auto unit = [](std::uint32_t h) { return static_cast<double>(h & 0xFFFFFF) / 16777216.0; };

    for (std::size_t idx = 0; idx < total; ++idx) {
        const std::uint32_t key_seed = hash32(static_cast<std::uint32_t>(idx + 1));
        const double clock = time_seconds * rate + unit(key_seed);
        const auto slot = static_cast<std::int64_t>(std::floor(clock));
        double b = 0.0;
        // This slot's star, and the tail of the previous slot's.
        for (std::int64_t n = slot - 1; n <= slot; ++n) {
            const std::uint32_t h =
                hash32(key_seed ^ static_cast<std::uint32_t>(n * 0x9E3779B1u) ^ 0x5bd1e995u);
            if (unit(h) >= chance) continue;
            const double born = static_cast<double>(n) + 0.6 * unit(hash32(h + 1));
            const double age = clock - born;  // in slots
            if (age < 0.0) continue;
            const double peak = 0.45 + 0.55 * unit(hash32(h + 2));
            const double attack = std::min(1.0, age / 0.06);
            const double envelope = attack * attack * (3.0 - 2.0 * attack) * std::exp(-age / 0.28);
            b = std::max(b, peak * envelope);
        }
        b = std::clamp(b, 0.0, 1.0);
        RgbColor c{};
        c.r = mix8(background_.r, star_color_.r, b);
        c.g = mix8(background_.g, star_color_.g, b);
        c.b = mix8(background_.b, star_color_.b, b);
        frame.setColor(idx, c);
    }

    fx_.apply(frame, star_color_);
}

void StarMatrixPreset::setKeyActivityProvider(KeyActivityProviderPtr provider) {
    fx_.attach(std::move(provider));
}

} // namespace kb::cfg
