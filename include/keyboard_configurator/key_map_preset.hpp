#pragma once

#include <unordered_map>
#include <string>

#include "keyboard_configurator/preset.hpp"
#include "keyboard_configurator/reactive_fx.hpp"

namespace kb::cfg {

class KeyMapPreset : public LightingPreset {
public:
    KeyMapPreset();

    std::string id() const override;
    void configure(const ParameterMap& params) override;
    [[nodiscard]] EffectSchema describe() const override;
    void render(const KeyboardModel& model,
                double time_seconds,
                KeyColorFrame& frame) override;
    // Static until a key is pressed, then animated while the light fades.
    [[nodiscard]] bool isAnimated() const noexcept override { return fx_.active(); }

    [[nodiscard]] bool reactsToKeys() const noexcept override { return fx_.enabled(); }
    void setKeyActivityProvider(KeyActivityProviderPtr provider) override;

private:
    ReactiveFx fx_{ReactiveFx::Defaults{false, ReactiveFx::Style::Glow, 1.2, 9.0, 0.45, 1.0, true}};
    std::unordered_map<std::string, RgbColor> label_colors_;
    RgbColor background_{};
};

}  // namespace kb::cfg
