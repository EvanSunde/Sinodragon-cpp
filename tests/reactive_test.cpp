// Checks that typing visibly lights the board for every reactive effect, that
// the light fades again, that reactions are measured in physical key space,
// and that presses are delivered to effects exactly once.
//
// Reactions run on the key-activity clock (real time), so this sleeps for a
// few hundred milliseconds in places; decays are set short to keep it quick.

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <memory>
#include <string>
#include <thread>

#include "keyboard_configurator/config_loader.hpp"
#include "keyboard_configurator/doom_fire_preset.hpp"
#include "keyboard_configurator/key_activity.hpp"
#include "keyboard_configurator/key_color_frame.hpp"
#include "keyboard_configurator/key_map_preset.hpp"
#include "keyboard_configurator/liquid_plasma_preset.hpp"
#include "keyboard_configurator/matrix_rain_preset.hpp"
#include "keyboard_configurator/preset_registry.hpp"
#include "keyboard_configurator/rainbow_wave_preset.hpp"
#include "keyboard_configurator/reactive_fx.hpp"
#include "keyboard_configurator/reactive_ripple_preset.hpp"
#include "keyboard_configurator/smoke_preset.hpp"
#include "keyboard_configurator/space_colonization_preset.hpp"
#include "keyboard_configurator/star_matrix_preset.hpp"
#include "keyboard_configurator/static_color_preset.hpp"

using namespace kb::cfg;

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
    std::cout << (ok ? "  ok   " : "  FAIL ") << what << '\n';
    if (!ok) ++failures;
}

double luma(RgbColor c) { return 0.2126 * c.r + 0.7152 * c.g + 0.0722 * c.b; }

void sleepMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

struct Case {
    std::string name;
    std::function<std::unique_ptr<LightingPreset>()> make;
    ParameterMap params;
    double min_gain;  // how much brighter the pressed key must get
};

}  // namespace

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "tests";
    // The test board config only needs [device]; the loader insists the
    // presets it names exist, and its [chroma] section names this one.
    PresetRegistry registry;
    registry.registerPreset("chroma", [] { return std::make_unique<StaticColorPreset>(); });
    ConfigLoader loader(registry);
    RuntimeConfig config = loader.loadFromFile(dir + "/chroma_keycodes.toml");
    const KeyboardModel& model = config.model;
    const auto g = model.indexForKey("G");
    if (!g) {
        std::cerr << "layout has no G key\n";
        return 2;
    }

    // --- The activity bus ------------------------------------------------------
    std::cout << "key activity\n";
    {
        auto bus = std::make_shared<KeyActivityProvider>(model.keyCount());
        std::uint64_t cursor = bus->latestSequence();
        bus->recordKeyPress(*g);
        bus->recordKeyPress(*g);
        check(bus->eventsSince(cursor).size() == 2, "eventsSince returns every new press");
        check(bus->eventsSince(cursor).empty(), "...and never the same press twice");
        bus->recordKeyPress(*g);
        check(bus->eventsSince(cursor).size() == 1, "...and picks up later presses");

        check(bus->heldKeys().size() == 1, "a pressed key is held");
        bus->recordKeyRelease(*g);
        check(bus->heldKeys().empty(), "a released key is not");

        int woken = 0;
        bus->setPressListener([&] { ++woken; });
        bus->recordKeyPress(*g);
        check(woken == 1, "a press wakes the listener (the renderer)");
        bus->setPressListener(nullptr);
    }

    // --- Physical geometry --------------------------------------------------------
    std::cout << "geometry\n";
    {
        auto bus = std::make_shared<KeyActivityProvider>(model.keyCount());
        ReactiveFx fx(ReactiveFx::Defaults{true, ReactiveFx::Style::Glow, 1.5, 9.0, 5.0, 1.0, false});
        fx.attach(bus);
        fx.update(model);
        check(fx.boardWidth() > fx.boardHeight(), "board is wider than tall (layout transposed)");

        double gx = 0, gy = 0;
        check(fx.position(*g, gx, gy), "G has a physical position");
        // Find the keys two to the right of G and two above it.
        std::optional<std::size_t> right, up;
        for (std::size_t k = 0; k < model.keyCount(); ++k) {
            double x = 0, y = 0;
            if (!fx.position(k, x, y)) continue;
            if (x == gx + 2 && y == gy) right = k;
            if (x == gx && y == gy - 2) up = k;
        }
        check(right && up, "keys two across and two up from G exist");
        if (right && up) {
            bus->recordKeyPress(*g);
            fx.update(model);
            KeyColorFrame frame(model.keyCount());
            frame.fill({0, 0, 0});
            fx.apply(frame, {255, 255, 255});
            const double across = luma(frame.color(*right));
            const double above = luma(frame.color(*up));
            check(across > 5.0 && std::fabs(across - above) <= 2.0,
                  "a glow reaches as far up as across (got " + std::to_string(across) + " vs " +
                      std::to_string(above) + ")");
        }
    }

    // --- Every reactive effect lights the pressed key, then lets go -------------
    std::cout << "effects react\n";
    const ParameterMap fast{{"reactive_decay", "0.12"}};
    auto with = [](ParameterMap base, ParameterMap extra) {
        for (auto& [k, v] : extra) base[k] = v;
        return base;
    };
    const std::vector<Case> cases = {
        {"liquid_plasma (dark palette, no `reactive` key)",
         [] { return std::make_unique<LiquidPlasmaPreset>(); },
         with(fast, {{"colors", "#000000,#330000,#FF4500"}, {"reactive_spread", "0.15"}}), 40.0},
        {"smoke", [] { return std::make_unique<SmokePreset>(); }, fast, 40.0},
        {"rainbow_wave", [] { return std::make_unique<RainbowWavePreset>(); }, fast, 25.0},
        {"star_matrix", [] { return std::make_unique<StarMatrixPreset>(); }, fast, 40.0},
        {"reactive_ripple", [] { return std::make_unique<ReactiveRipplePreset>(); },
         {{"decay_time", "0.12"}}, 40.0},
        {"static_color reactive=true", [] { return std::make_unique<StaticColorPreset>(); },
         with(fast, {{"color", "#200000"}, {"reactive", "true"}}), 60.0},
        {"key_map reactive=true", [] { return std::make_unique<KeyMapPreset>(); },
         with(fast, {{"background", "#000020"}, {"reactive", "true"}}), 60.0},
    };

    for (const auto& c : cases) {
        auto bus = std::make_shared<KeyActivityProvider>(model.keyCount());
        auto pressed = c.make();
        auto quiet = c.make();
        pressed->configure(c.params);
        quiet->configure(c.params);
        pressed->setKeyActivityProvider(bus);
        quiet->setKeyActivityProvider(std::make_shared<KeyActivityProvider>(model.keyCount()));

        KeyColorFrame a(model.keyCount()), b(model.keyCount());
        pressed->render(model, 1.0, a);
        quiet->render(model, 1.0, b);

        bus->recordKeyPress(*g);
        bus->recordKeyRelease(*g);
        sleepMs(15);
        pressed->render(model, 1.0, a);
        quiet->render(model, 1.0, b);
        const double gain = luma(a.color(*g)) - luma(b.color(*g));
        check(pressed->reactsToKeys(), c.name + ": reacts to keys");
        check(gain >= c.min_gain, c.name + ": pressed key brightens (+" +
                                      std::to_string(static_cast<int>(gain)) + ")");
        check(pressed->isAnimated(), c.name + ": animates while the light fades");

        sleepMs(900);
        pressed->render(model, 1.0, a);
        quiet->render(model, 1.0, b);
        double residue = 0.0;
        for (std::size_t k = 0; k < model.keyCount(); ++k) {
            residue = std::max(residue, std::fabs(luma(a.color(k)) - luma(b.color(k))));
        }
        check(residue < 3.0, c.name + ": light has faded (residue " +
                                 std::to_string(static_cast<int>(residue)) + ")");
    }

    {
        auto bus = std::make_shared<KeyActivityProvider>(model.keyCount());
        StaticColorPreset plain;
        plain.configure({{"color", "#202020"}});
        plain.setKeyActivityProvider(bus);
        check(!plain.reactsToKeys(), "static_color stays still unless asked to react");
        check(!plain.isAnimated(), "...and costs no frames");
    }

    // --- Effects with a reaction of their own -----------------------------------
    std::cout << "native reactions\n";
    {
        auto bus = std::make_shared<KeyActivityProvider>(model.keyCount());
        DoomFirePreset fire;
        fire.configure({{"spark_chance", "0"}});  // no base fire: only what we light
        fire.setKeyActivityProvider(bus);
        KeyColorFrame frame(model.keyCount());
        fire.render(model, 0.5, frame);
        bus->recordKeyPress(*g);
        bus->recordKeyRelease(*g);
        fire.render(model, 0.52, frame);
        check(luma(frame.color(*g)) > 120.0, "doom_fire: a pressed key catches fire");
    }
    {
        // With a lit base row and nothing else, heat must climb from the bottom
        // of the board (Ctrl/Space) towards the top (Esc/F-keys) -- it used to
        // burn sideways from the right-hand column.
        auto bus = std::make_shared<KeyActivityProvider>(model.keyCount());
        DoomFirePreset fire;
        fire.configure({{"reactive", "false"}});
        fire.setKeyActivityProvider(bus);
        KeyColorFrame frame(model.keyCount());
        // Fire is random, so compare averages over many frames: a single
        // frame can have one tall flame anywhere (this check used to fail
        // about one run in twelve on exactly that).
        double bottom = 0.0, top = 0.0, right = 0.0;
        int samples = 0;
        auto pair = [&](const char* a, const char* b) {
            return (luma(frame.color(*model.indexForKey(a))) + luma(frame.color(*model.indexForKey(b)))) / 2.0;
        };
        for (int i = 0; i <= 300; ++i) {
            fire.render(model, 0.01 + i * 0.033, frame);
            if (i < 60) continue;  // let the fire build first
            bottom += pair("Ctrl", "Alt");
            top += pair("F3", "F7");
            right += pair("Del", "PgDn");
            ++samples;
        }
        bottom /= samples;
        top /= samples;
        right /= samples;
        check(bottom > top, "doom_fire: hotter at the bottom row than at the top (" +
                                std::to_string(static_cast<int>(bottom)) + " vs " +
                                std::to_string(static_cast<int>(top)) + ")");
        check(bottom >= right * 0.8, "doom_fire: no longer hottest down the right-hand column");
    }
    {
        auto bus = std::make_shared<KeyActivityProvider>(model.keyCount());
        MatrixRainPreset rain;
        rain.configure({{"density", "0"}});  // no ambient drops
        rain.setKeyActivityProvider(bus);
        KeyColorFrame frame(model.keyCount());
        rain.render(model, 1.0, frame);
        bus->recordKeyPress(*g);
        rain.render(model, 1.01, frame);
        check(luma(frame.color(*g)) > 150.0, "matrix_rain: a press starts a drop at the key");
    }

    {
        // The `food` profile relies on this reacting with no `reactive` key.
        auto bus = std::make_shared<KeyActivityProvider>(model.keyCount());
        SpaceColonizationPreset vines;
        // The settings of the user's `food` profile layer.
        vines.configure({{"interaction_mode", "food"}, {"attractors", "800"},
                         {"growth_interval", "0.02"}, {"influence_dist", "0.6"},
                         {"kill_dist", "0.05"}, {"segment_len", "0.03"},
                         {"thickness", "0.03"}, {"lifespan", "10.0"}, {"fade_time", "20.0"},
                         {"color_root", "#d33e0f"}, {"color_tip", "#00ff33"}});
        vines.setKeyActivityProvider(bus);
        check(vines.reactsToKeys(), "space_colonization: reacts by default");
        KeyColorFrame frame(model.keyCount());
        vines.render(model, 0.1, frame);
        bus->recordKeyPress(*g);
        double lit = 0.0;
        for (int i = 1; i <= 30; ++i) {
            vines.render(model, 0.1 + i * 0.033, frame);
            if (i == 2) bus->recordKeyPress(*model.indexForKey("L"));
        }
        for (std::size_t k = 0; k < model.keyCount(); ++k) lit = std::max(lit, luma(frame.color(k)));
        check(lit > 30.0, "space_colonization: a press grows a visible vine (peak " +
                              std::to_string(static_cast<int>(lit)) + ")");
    }

    std::cout << (failures == 0 ? "all passed\n" : std::to_string(failures) + " failed\n");
    return failures == 0 ? 0 : 1;
}
