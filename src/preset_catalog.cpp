#include "keyboard_configurator/preset_catalog.hpp"

#include "keyboard_configurator/chroma_preset.hpp"
#include "keyboard_configurator/doom_fire_preset.hpp"
#include "keyboard_configurator/key_map_preset.hpp"
#include "keyboard_configurator/liquid_plasma_preset.hpp"
#include "keyboard_configurator/rainbow_wave_preset.hpp"
#include "keyboard_configurator/reaction_diffusion_preset.hpp"
#include "keyboard_configurator/reactive_ripple_preset.hpp"
#include "keyboard_configurator/smoke_preset.hpp"
#include "keyboard_configurator/life_preset.hpp"
#include "keyboard_configurator/pong_preset.hpp"
#include "keyboard_configurator/snake_preset.hpp"
#include "keyboard_configurator/tetris_preset.hpp"
#include "keyboard_configurator/typing_heatmap_preset.hpp"
#include "keyboard_configurator/space_colonization_preset.hpp"
#include "keyboard_configurator/star_matrix_preset.hpp"
#include "keyboard_configurator/static_color_preset.hpp"
#include "keyboard_configurator/status_light_preset.hpp"
#include "keyboard_configurator/system_meter_preset.hpp"
#include "keyboard_configurator/matrix_rain_preset.hpp"
#include "keyboard_configurator/pomodoro_preset.hpp"
#include "keyboard_configurator/lightning_preset.hpp"
#include "keyboard_configurator/fireworks_preset.hpp"
#include "keyboard_configurator/connect_four_preset.hpp"
#include "keyboard_configurator/breakout_preset.hpp"
#include "keyboard_configurator/flappy_preset.hpp"
#include "keyboard_configurator/simon_preset.hpp"
#include "keyboard_configurator/reaction_preset.hpp"
#include "keyboard_configurator/premium_presets.hpp"
#include "keyboard_configurator/audio_preset.hpp"
#include "keyboard_configurator/screen_preset.hpp"

namespace kb::cfg {

PresetRegistry builtinPresets() {
    PresetRegistry registry;
    registry.registerPreset("static_color", [] { return std::make_unique<StaticColorPreset>(); });
    registry.registerPreset("rainbow_wave", [] { return std::make_unique<RainbowWavePreset>(); });
    registry.registerPreset("star_matrix", [] { return std::make_unique<StarMatrixPreset>(); });
    registry.registerPreset("key_map", [] { return std::make_unique<KeyMapPreset>(); });
    registry.registerPreset("liquid_plasma", [] { return std::make_unique<LiquidPlasmaPreset>(); });
    registry.registerPreset("reaction_diffusion", [] { return std::make_unique<ReactionDiffusionPreset>(); });
    registry.registerPreset("space_colonization", [] { return std::make_unique<SpaceColonizationPreset>(); });
    registry.registerPreset("smoke", [] { return std::make_unique<SmokePreset>(); });
    registry.registerPreset("doom_fire", [] { return std::make_unique<DoomFirePreset>(); });
    registry.registerPreset("reactive_ripple", [] { return std::make_unique<ReactiveRipplePreset>(); });
    registry.registerPreset("snake", [] { return std::make_unique<SnakePreset>(); });
    registry.registerPreset("tetris", [] { return std::make_unique<TetrisPreset>(); });
    registry.registerPreset("pong", [] { return std::make_unique<PongPreset>(); });
    registry.registerPreset("life", [] { return std::make_unique<LifePreset>(); });
    registry.registerPreset("typing_heatmap", [] { return std::make_unique<TypingHeatmapPreset>(); });
    registry.registerPreset("system_meter", [] { return std::make_unique<SystemMeterPreset>(); });
    registry.registerPreset("status_light", [] { return std::make_unique<StatusLightPreset>(); });
    registry.registerPreset("matrix_rain", [] { return std::make_unique<MatrixRainPreset>(); });
    registry.registerPreset("pomodoro", [] { return std::make_unique<PomodoroPreset>(); });
    registry.registerPreset("lightning", [] { return std::make_unique<LightningPreset>(); });
    registry.registerPreset("fireworks", [] { return std::make_unique<FireworksPreset>(); });
    registry.registerPreset("connect4", [] { return std::make_unique<ConnectFourPreset>(); });
    registry.registerPreset("breakout", [] { return std::make_unique<BreakoutPreset>(); });
    registry.registerPreset("flappy", [] { return std::make_unique<FlappyPreset>(); });
    registry.registerPreset("simon", [] { return std::make_unique<SimonPreset>(); });
    registry.registerPreset("reaction", [] { return std::make_unique<ReactionPreset>(); });
    registry.registerPreset("chroma", [] { return std::make_unique<ChromaPreset>(); });
    registry.registerPreset("aurora", [] { return std::make_unique<AuroraPreset>(); });
    registry.registerPreset("pacifica", [] { return std::make_unique<PacificaPreset>(); });
    registry.registerPreset("breathing", [] { return std::make_unique<BreathingPreset>(); });
    registry.registerPreset("metaballs", [] { return std::make_unique<MetaballsPreset>(); });
    registry.registerPreset("flow", [] { return std::make_unique<FlowPreset>(); });
    registry.registerPreset("web", [] { return std::make_unique<WebPreset>(); });
    registry.registerPreset("audio", [] { return std::make_unique<AudioPreset>(); });
    registry.registerPreset("screen", [] { return std::make_unique<ScreenPreset>(); });
    return registry;
}

}  // namespace kb::cfg
