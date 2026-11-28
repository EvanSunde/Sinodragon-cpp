#pragma once

#include "keyboard_configurator/preset.hpp"

namespace kb::cfg {

class StaticColorPreset : public LightingPreset {
public:
    StaticColorPreset();

    std::string id() const override;
    void configure(const ParameterMap& params) override;
    [[nodiscard]] EffectSchema describe() const override;
    void render(const KeyboardModel& model,
                double time_seconds,
                KeyColorFrame& frame) override;
    [[nodiscard]] bool isAnimated() const noexcept override { return false; }

private:
    RgbColor color_;
};

}  // namespace kb::cfg
