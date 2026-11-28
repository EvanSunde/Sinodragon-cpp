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
