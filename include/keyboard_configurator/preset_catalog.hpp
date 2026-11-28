#pragma once

#include "keyboard_configurator/preset_registry.hpp"

namespace kb::cfg {

// Every effect the daemon ships, by the `type` name configs use.
[[nodiscard]] PresetRegistry builtinPresets();

}  // namespace kb::cfg
