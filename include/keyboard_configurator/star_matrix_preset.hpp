#pragma once

#include <vector>

#include "keyboard_configurator/preset.hpp"
#include "keyboard_configurator/reactive_fx.hpp"

namespace kb::cfg {

class StarMatrixPreset : public LightingPreset {
public:
    StarMatrixPreset();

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
    ReactiveFx fx_{ReactiveFx::Defaults{true, ReactiveFx::Style::Sparkle, 2.0, 9.0, 0.5, 1.0, true}};
    // Parameters
    RgbColor star_color_{255, 255, 255};
    RgbColor background_{0, 0, 0};
    double density_{0.15};      // fraction of keys twinkling at a time
    double speed_{1.5};         // speed of twinkle cycle

    static std::uint32_t hash32(std::uint32_t x);
};

}  // namespace kb::cfg
