#pragma once

#include <vector>

#include "keyboard_configurator/preset.hpp"
#include "keyboard_configurator/reactive_fx.hpp"

namespace kb::cfg {

class ReactiveRipplePreset : public LightingPreset {
public:
    std::string id() const override { return "reactive_ripple"; }
    void configure(const ParameterMap& params) override;
    [[nodiscard]] EffectSchema describe() const override;
    void render(const KeyboardModel& model,
                double time_seconds,
                KeyColorFrame& frame) override;
    [[nodiscard]] bool isAnimated() const noexcept override { return true; }

    [[nodiscard]] bool reactsToKeys() const noexcept override { return fx_.enabled(); }
    void setKeyActivityProvider(KeyActivityProviderPtr provider) override;

private:
    ReactiveFx fx_{ReactiveFx::Defaults{true, ReactiveFx::Style::Ripple, 1.2, 12.0, 1.2, 1.0, false}};
    RgbColor base_color_{0, 0, 0};
};

}  // namespace kb::cfg
