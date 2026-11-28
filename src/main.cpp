#include <chrono>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <optional>
#include <iostream>
#include <memory>
#include <string>
#include <thread>

#include "keyboard_configurator/app_options.hpp"
#include "keyboard_configurator/chroma_preset.hpp"
#include "keyboard_configurator/chroma_server.hpp"
#include "keyboard_configurator/config_loader.hpp"
#include "keyboard_configurator/configurator_cli.hpp"
#include "keyboard_configurator/control_server.hpp"
#include "keyboard_configurator/runtime.hpp"
#include "keyboard_configurator/shutdown_signal.hpp"
#include "keyboard_configurator/single_instance.hpp"
#include "keyboard_configurator/web_server.hpp"

#include "keyboard_configurator/doom_fire_preset.hpp"
#include "keyboard_configurator/key_activity_watcher.hpp"
#include "keyboard_configurator/key_map_preset.hpp"
#include "keyboard_configurator/liquid_plasma_preset.hpp"
#include "keyboard_configurator/rainbow_wave_preset.hpp"
#include "keyboard_configurator/reaction_diffusion_preset.hpp"
#include "keyboard_configurator/reactive_ripple_preset.hpp"
#include "keyboard_configurator/shortcut_watcher.hpp"
#include "keyboard_configurator/window_source.hpp"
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

using namespace kb::cfg;

namespace {

constexpr const char* kVersion = "0.2.0";

PresetRegistry buildRegistry() {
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
    return registry;
}

// Daemon mode has no prompt to sit in, so it just waits until something asks
// it to stop: a signal, a control-socket quit, or a config change.
void waitForShutdown(const Runtime& runtime) {
    while (!shutdownRequested() && !runtime.shouldQuit() && !runtime.configChanged()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
}

// A config that does not parse is fatal for an interactive run, but a daemon
// that exits on it just gets restarted into the same error every few seconds
// by systemd. So the daemon says what is wrong and waits for the file to
// change (checking at least every 30 s), then tries again. Empty only when a
// shutdown was requested while waiting.
std::optional<RuntimeConfig> loadConfigOrWait(const ConfigLoader& loader, const std::string& path,
                                              bool wait_on_error) {
    namespace fs = std::filesystem;
    for (;;) {
        try {
            return loader.loadFromFile(path);
        } catch (const std::exception& ex) {
            if (!wait_on_error) {
                throw;
            }
            std::cerr << "[Main] Cannot load the config: " << ex.what() << "\n"
                      << "       Waiting for " << (path.empty() ? "it" : path)
                      << " to be fixed; the keyboard is left as it is.\n";
        }

        std::error_code before_ec;
        const auto before = fs::last_write_time(path, before_ec);
        const auto give_up = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (!shutdownRequested() && std::chrono::steady_clock::now() < give_up) {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            std::error_code now_ec;
            const auto now = fs::last_write_time(path, now_ec);
            if (static_cast<bool>(now_ec) != static_cast<bool>(before_ec) ||
                (!now_ec && now != before)) {
                // Let an editor finish writing before reading it.
                std::this_thread::sleep_for(std::chrono::milliseconds(300));
                break;
            }
        }
        if (shutdownRequested()) {
            return std::nullopt;
        }
    }
}

}  // namespace

int main(int argc, char** argv) {
    // Under systemd stdout is a pipe, which C stdio fully buffers: log lines
    // such as "Reconnected" then reached the journal only when the daemon
    // exited, stamped with the wrong time. Line buffering fixes both.
    std::setvbuf(stdout, nullptr, _IOLBF, 0);

    const AppOptions options = parseArgs(argc, argv);

    if (!options.valid) {
        std::cerr << "sinodragon: " << options.error << "\n\n" << usageText() << '\n';
        return 2;
    }
    if (options.show_help) {
        std::cout << usageText() << '\n';
        return 0;
    }
    if (options.show_version) {
        std::cout << "sinodragon " << kVersion << '\n';
        return 0;
    }

    installShutdownHandlers();

    // Refuse to start a second instance before touching the device: two daemons
    // driving one keyboard fight over every frame. The lock is held for the
    // whole run, reload-restarts included, and released when the process exits.
    // --preview drives no hardware, so it does not take the lock.
    SingleInstanceLock instance_lock;
    if (options.single_instance && !options.preview) {
        const std::string lock_path =
            options.lock_path.empty()
                ? defaultLockPath(options.socket_path.empty() ? defaultControlSocketPath()
                                                              : options.socket_path)
                : options.lock_path;
        if (!instance_lock.acquire(lock_path)) {
            std::cerr << "sinodragon: " << instance_lock.error() << "\n"
                      << "            Stop the running instance first, or pass --socket/--lock to run\n"
                      << "            a second one for a different keyboard.\n";
            return 3;
        }
    }

    try {
        const auto registry = buildRegistry();
        ConfigLoader loader(registry);
        if (options.preview) {
            loader.forceTransport("preview");
        }

        // The configurator outlives runtime restarts, so an open window keeps
        // working across a [device] change: same port, same token.
        std::unique_ptr<WebServer> web;

        while (true) {
            std::optional<RuntimeConfig> config =
                loadConfigOrWait(loader, options.config_path, options.daemon);
            if (!config) {
                std::cout << "[Main] Signal " << shutdownSignal() << "; shutting down.\n";
                break;
            }
            if (!web && options.enable_ui && config->ui.enabled && options.enable_socket) {
                web = std::make_unique<WebServer>(loader, options.config_path, config->ui.port);
                if (!web->start()) {
                    web.reset();
                }
            }
            Runtime runtime(std::move(*config), options.config_path, loader);

            // Not fatal: the runtime keeps trying from its render thread, so a
            // keyboard plugged in later (or slow to enumerate at boot) lights
            // up without a restart.
            runtime.connect();

            runtime.start();

            std::unique_ptr<KeyActivityWatcher> key_watcher;
            if (runtime.model().hasKeycodeMap()) {
                key_watcher = std::make_unique<KeyActivityWatcher>(runtime.model(), runtime.keyActivity());
                key_watcher->start();
            }

            std::unique_ptr<ShortcutWatcher> shortcuts;
            std::unique_ptr<WindowSource> windows;

            // A snapshot, because the config watcher may already be running and
            // a reload replaces the runtime's copy underneath us.
            const std::optional<HyprConfig> hypr_snapshot = runtime.hyprConfig();
            if (hypr_snapshot && hypr_snapshot->enabled) {
                const HyprConfig& hypr_config = *hypr_snapshot;
                if (hypr_config.shortcuts_overlay_preset_index >= 0) {
                    shortcuts = std::make_unique<ShortcutWatcher>(runtime.model(), runtime, hypr_config,
                                                                 runtime.model().keyCount());
                    shortcuts->start();
                    // A reload rebuilds the shortcut tables in place rather
                    // than restarting the evdev watcher.
                    runtime.setConfigObserver([watcher = shortcuts.get()](const HyprConfig& updated) {
                        watcher->reconfigure(updated);
                    });
                }

                windows = createWindowSource(hypr_config.window_source, hypr_config.events_socket);
                if (windows) {
                    std::cout << "[Window] Focus source: " << windows->id() << ".\n";
                    windows->start([&runtime, watcher = shortcuts.get()](const WindowInfo& info) {
                        // Always update the base profile. While a modifier is
                        // held the runtime stores it under the overlay instead
                        // of showing it, and reveals it on release -- so the
                        // profile is always correct without the flicker of
                        // swapping it live beneath the overlay.
                        if (watcher != nullptr) {
                            watcher->setActiveWindow(info.window_class, info.title);
                        }
                        runtime.activateProfileForWindow(info.window_class, info.title);
                    });
                }
            }

            std::unique_ptr<ControlServer> control;
            if (options.enable_socket) {
                control = std::make_unique<ControlServer>(
                    runtime, options.socket_path.empty() ? defaultControlSocketPath()
                                                         : options.socket_path);
                if (!control->start()) {
                    // A daemon that cannot be controlled is still better than
                    // no daemon; carry on with the lighting.
                    std::cerr << "[Main] Continuing without a control socket.\n";
                    control.reset();
                }
            }

            // Razer Chroma SDK apps: games through the chroma-shim DLL, and
            // anything speaking the REST API directly. Frames are pushed in,
            // so nothing here polls.
            std::unique_ptr<ChromaServer> chroma;
            const ChromaConfig chroma_config = runtime.chromaConfig();
            if (chroma_config.listen && options.enable_chroma) {
                ChromaServer::Callbacks callbacks;
                callbacks.on_frame = [&runtime] { runtime.chromaFrame(); };
                callbacks.on_idle = [&runtime] { runtime.chromaIdle(); };
                chroma = std::make_unique<ChromaServer>(runtime.chromaState(), chroma_config.port,
                                                        chroma_config.timeout, std::move(callbacks));
                if (!chroma->start()) {
                    // Lighting works without it; `chroma status` says why.
                    chroma.reset();
                }
            }

            if (web) {
                WebServer::Environment env;
                env.window_source = windows ? windows->id() : std::string{};
                if (key_watcher) {
                    env.input_devices = [watcher = key_watcher.get()] { return watcher->devices(); };
                }
                web->attach(&runtime, std::move(env));
            }

            if (options.daemon) {
                std::cout << "[Main] Running in daemon mode; send SIGTERM to stop.\n" << std::flush;
                waitForShutdown(runtime);
            } else {
                ConfiguratorCLI cli(runtime);
                cli.run();
            }

            // First: its requests reach into the runtime and the watchers.
            if (web) {
                web->detach();
            }
            if (control) {
                control->stop();
            }
            // Before the runtime goes: its callbacks point into it.
            if (chroma) {
                chroma->stop();
            }
            if (key_watcher) {
                key_watcher->stop();
            }
            if (windows) {
                windows->stop();
            }
            if (shortcuts) {
                shortcuts->stop();
            }

            const bool reload = runtime.configChanged() && !runtime.shouldQuit() && !shutdownRequested();

            if (shutdownRequested()) {
                std::cout << "[Main] Signal " << shutdownSignal() << "; shutting down.\n";
            }

            // Stop the render thread *before* blanking: otherwise the next
            // frame it pushes lands on top of the black one and the keyboard
            // stays lit after we exit.
            runtime.stop();

            if (!reload) {
                runtime.blank();
            }

            if (!reload) {
                break;
            }
            std::cout << "[Main] Reloading configuration...\n";
        }

        if (web) {
            web->stop();
        }
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "Fatal error: " << ex.what() << "\n";
        return 1;
    }
}
