#pragma once

#include "keyboard_configurator/preset.hpp"
#include "keyboard_configurator/reactive_fx.hpp"

namespace kb::cfg {

class RainbowWavePreset : public LightingPreset {
public:
    std::string id() const override;
    void configure(const ParameterMap& params) override;
    [[nodiscard]] EffectSchema describe() const override;
    void render(const KeyboardModel& model,
                double time_seconds,
                KeyColorFrame& frame) override;
    [[nodiscard]] bool isAnimated() const noexcept override { return true; }

    [[nodiscard]] bool reactsToKeys() const noexcept override { return fx_.enabled(); }
    void setKeyActivityProvider(KeyActivityProviderPtr provider) override;

private:
    ReactiveFx fx_{ReactiveFx::Defaults{true, ReactiveFx::Style::Ripple, 1.2, 12.0, 0.6, 1.0, true}};
    double speed_{0.5};
    double scale_{0.15};
    double saturation_{1.0};
    double value_{1.0};
    bool use_tint_{false};
    double tint_mix_{0.5};
    RgbColor tint_{};
};

}  // namespace kb::cfg
