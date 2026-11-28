#pragma once

#include <string>

#include "keyboard_configurator/chroma_state.hpp"
#include "keyboard_configurator/effect_schema.hpp"
#include "keyboard_configurator/key_activity.hpp"
#include "keyboard_configurator/key_color_frame.hpp"
#include "keyboard_configurator/keyboard_model.hpp"
#include "keyboard_configurator/system_state.hpp"
#include "keyboard_configurator/types.hpp"

namespace kb::cfg {

class LightingPreset {
public:
    virtual ~LightingPreset() = default;

    virtual std::string id() const = 0;
    virtual void configure(const ParameterMap& params) { (void)params; }

    // Name, category, one-line description and every setting configure()
    // reads, with its range, default and a plain-language explanation. The
    // configurator UI is generated from this.
    [[nodiscard]] virtual EffectSchema describe() const { return {}; }
    virtual void render(const KeyboardModel& model,
                        double time_seconds,
                        KeyColorFrame& frame) = 0;
    [[nodiscard]] virtual bool isAnimated() const noexcept { return false; }
    // Whether this layer currently lights up in response to typing. The
    // renderer raises the frame rate while you type when any visible layer
    // does, so reactions are smooth even with a slow ambient frame interval.
    [[nodiscard]] virtual bool reactsToKeys() const noexcept { return false; }
    virtual void setKeyActivityProvider(KeyActivityProviderPtr provider) {
        (void)provider;
    }

    // Only the data-driven presets care; the rest ignore it.
    virtual void setSystemState(SystemStatePtr state) { (void)state; }

    // Frames from Razer Chroma SDK apps; only the chroma preset uses it.
    virtual void setChromaState(ChromaStatePtr state) { (void)state; }
};

}  // namespace kb::cfg
