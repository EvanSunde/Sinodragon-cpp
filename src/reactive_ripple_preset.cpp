#include "keyboard_configurator/reactive_ripple_preset.hpp"

#include <algorithm>
#include <string>

namespace kb::cfg {

// Rings of light spreading from each keystroke, over `base_color`.
//
// Built on ReactiveFx with the ripple style. The original parameters are kept
// and translated: they were in a 0..1 space that squashed six physical rows
// and sixteen columns into the same range (and swapped them), so a ring was a
// stretched oval running the wrong way. ReactiveFx measures in keys.
//   wave_speed  board-widths per second -> keys per second (x6)
//   thickness   board fraction          -> ring size in keys (x10)
//   decay_time  seconds, unchanged
//   intensity   unchanged
//   color       the ring colour
// Any reactive_* key may be given directly too, and wins.
void ReactiveRipplePreset::configure(const ParameterMap& params) {
    auto number = [&](const char* key, double fallback) {
        if (auto it = params.find(key); it != params.end()) {
            try {
                return std::stod(it->second);
            } catch (...) {
            }
        }
        return fallback;
    };

    ParameterMap translated;
    translated["reactive_speed"] = std::to_string(std::max(0.1, number("wave_speed", 2.0)) * 6.0);
    translated["reactive_size"] = std::to_string(std::max(0.03, number("thickness", 0.12)) * 10.0);
    translated["reactive_decay"] = std::to_string(std::max(0.05, number("decay_time", 1.2)));
    translated["reactive_intensity"] = std::to_string(std::max(0.0, number("intensity", 1.0)));
    translated["reactive_color"] = "#00AAFF";
    if (auto it = params.find("color"); it != params.end()) {
        translated["reactive_color"] = it->second;
    }
    translated["reactive_style"] = "ripple";
    for (const auto& [key, value] : params) {
        if (key.rfind("reactive", 0) == 0) {
            translated[key] = value;
        }
    }
    fx_.configure(translated);

    if (auto it = params.find("base_color"); it != params.end()) {
        base_color_ = color::hex(it->second, base_color_);
    }
}

EffectSchema ReactiveRipplePreset::describe() const {
    EffectSchema described{
        "Ripples",
        "reactive",
        "Every keypress sends a ring of light spreading out across the board from the key you hit.",
        {
            schema::color("color", "#00AAFF",
                          "The colour of the rings. Overlapping rings add together, so busy typing "
                          "gets brighter."),
            schema::color("base_color", "#000000",
                          "The background the rings travel over while nothing is happening. Black "
                          "lets the layers underneath show through with an additive blend."),
            schema::real("wave_speed", 0.1, 10.0, 0.1, 2.0,
                         "How fast each ring spreads; 1 is about six keys per second. Higher = rings "
                         "race across the keyboard; lower = slow, lingering swells."),
            schema::real("decay_time", 0.05, 10.0, 0.05, 1.2,
                         "Seconds a ring takes to fade. Higher = rings stay bright and reach "
                         "further; lower = short flicks that die near the key."),
            schema::real("thickness", 0.03, 1.6, 0.01, 0.12,
                         "How wide the ring of light is; 0.1 is about one key. Higher = fat, soft "
                         "bands; lower = thin, crisp rings."),
            schema::real("intensity", 0.0, 2.0, 0.05, 1.0,
                         "Brightness of each ring. Above 1 the colour saturates towards full "
                         "strength sooner; 0 hides the rings."),
        },
    };
    // Its own names cover the shared speed, size, decay, brightness and colour.
    fx_.extendSchema(described, {"reactive_speed", "reactive_size", "reactive_decay", "reactive_intensity",
                                 "reactive_color"});
    return described;
}

void ReactiveRipplePreset::setKeyActivityProvider(KeyActivityProviderPtr provider) {
    fx_.attach(std::move(provider));
}

void ReactiveRipplePreset::render(const KeyboardModel& model,
                                  double /*time_seconds*/,
                                  KeyColorFrame& frame) {
    if (frame.size() != model.keyCount()) {
        frame.resize(model.keyCount());
    }
    fx_.update(model);
    frame.fill(base_color_);
    fx_.apply(frame, RgbColor{0, 170, 255});
}

}  // namespace kb::cfg
