// Effect behaviour: what presets actually draw, on the shipped layout.
//
//   ctest --test-dir build        (or: build/presets_test tests)

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <utility>

#include "keyboard_configurator/breakout_preset.hpp"
#include "keyboard_configurator/keyboard_model.hpp"
#include "keyboard_configurator/preset_catalog.hpp"
#include "keyboard_configurator/system_state.hpp"

using namespace kb::cfg;
namespace fs = std::filesystem;

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << '\n';
    if (!ok) {
        ++failures;
    }
}

KeyboardModel loadLayout(const fs::path& csv) {
    KeyboardModel::Layout layout;
    std::ifstream in(csv);
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        KeyboardModel::LayoutRow row;
        std::stringstream ss(line);
        std::string cell;
        while (std::getline(ss, cell, ',')) row.push_back(cell);
        layout.push_back(std::move(row));
    }
    return KeyboardModel("Test", 1, 2, {8, 10}, 400, std::move(layout));
}

int brightness(RgbColor c) { return c.r + c.g + c.b; }

RgbColor colorOf(const KeyboardModel& model, const KeyColorFrame& frame, const std::string& key) {
    return frame.color(*model.indexForKey(key));
}

// --- Physical orientation -------------------------------------------------------

void testOrientation(const PresetRegistry& registry, const KeyboardModel& model) {
    // The shipped layout lists keys column by column.
    check(model.isColumnMajor(), "the shipped layout is column-major");
    check(model.gridWidth() == 16 && model.gridHeight() == 6, "its physical grid is 16 wide, 6 high");
    const auto esc = model.gridCell(*model.indexForKey("Esc"));
    const auto ctrl = model.gridCell(*model.indexForKey("Ctrl"));
    const auto right = model.gridCell(*model.indexForKey("Right"));
    check(esc.x == 0 && esc.y == 0, "Esc is top left");
    check(ctrl.x == 0 && ctrl.y == 5, "Ctrl is bottom left");
    check(right.x == 15 && right.y == 5, "Right is bottom right");

    // One fire step lights only the bottom two physical rows.
    auto fire = registry.create("doom_fire");
    fire->configure({{"spark_chance", "1"}, {"spark_intensity", "1"}, {"cooling", "0"}, {"step_interval", "0.1"}});
    KeyColorFrame frame(model.keyCount());
    fire->render(model, 1.0, frame);
    fire->render(model, 1.15, frame);
    const int dark = brightness({7, 7, 7});
    check(brightness(colorOf(model, frame, "Ctrl")) > 200 && brightness(colorOf(model, frame, "Left")) > 200,
          "doom_fire ignites the bottom row (Ctrl, Left)");
    const auto& labels = model.keyLabels();
    int lit_ctrl = 0;
    for (std::size_t i = 0; i < labels.size(); ++i) {
        if (labels[i] == "Ctrl" && brightness(frame.color(i)) > 200) ++lit_ctrl;
    }
    check(lit_ctrl == 2, "doom_fire lights both Ctrl keys, not just the first");
    check(brightness(colorOf(model, frame, "Esc")) <= dark && brightness(colorOf(model, frame, "Del")) <= dark,
          "doom_fire has not reached the top row (Esc, Del) after one step");
}

// --- Defaults ---------------------------------------------------------------------

void testStarMatrixDefault(const PresetRegistry& registry, const KeyboardModel& model) {
    // With no settings at all, some stars must show.
    auto stars = registry.create("star_matrix");
    stars->configure({});
    KeyColorFrame frame(model.keyCount());
    int brightest = 0;
    bool white = true;
    for (double t = 0.0; t < 4.0; t += 0.05) {
        stars->render(model, t, frame);
        for (const auto& c : frame.colors()) {
            brightest = std::max(brightest, brightness(c));
            white = white && c.r == c.g && c.g == c.b;
        }
    }
    check(brightest > 300 && white, "star_matrix without `star` twinkles white");
    check(stars->describe().params.front().default_value == "#FFFFFF", "star_matrix describes `star` as white");
}

// A huge but valid zoom used to overflow an int cast in render() and crash.
void testReactionDiffusionHugeZoom(const PresetRegistry& registry, const KeyboardModel& model) {
    auto rd = registry.create("reaction_diffusion");
    rd->configure({{"zoom", "1e20"}});
    KeyColorFrame frame(model.keyCount());
    for (double t = 0.0; t < 0.5; t += 0.05) {
        rd->render(model, t, frame);
    }
    check(true, "reaction_diffusion survives zoom = 1e20");
}

// --- system_meter ------------------------------------------------------------------

void testSystemMeterCustomCase(const PresetRegistry& registry, const KeyboardModel& model) {
    auto state = std::make_shared<SystemState>();
    state->setMetric("Build", 1.0);
    auto meterFor = [&](const std::string& metric) {
        auto meter = registry.create("system_meter");
        meter->setSystemState(state);
        meter->configure({{"metric", metric}, {"bar_keys", "F1,F2"}, {"smoothing", "0"}});
        KeyColorFrame frame(model.keyCount());
        meter->render(model, 1.0, frame);
        return brightness(colorOf(model, frame, "F2"));
    };
    check(meterFor("Build") > 0, "system_meter reads a custom metric named with capitals");
    check(meterFor("custom:Build") > 0, "system_meter reads custom:<Name> with capitals");
    check(meterFor("build") == 0, "custom metric names stay case-sensitive");

    // Re-configuring to another metric forgets the old custom name.
    auto meter = registry.create("system_meter");
    meter->setSystemState(state);
    meter->configure({{"metric", "custom:Build"}, {"bar_keys", "F1,F2"}, {"smoothing", "0"}});
    meter->configure({{"metric", "Deploy"}});
    KeyColorFrame frame(model.keyCount());
    meter->render(model, 1.0, frame);
    check(brightness(colorOf(model, frame, "F2")) == 0, "system_meter forgets a replaced custom metric");
}

// --- breakout ----------------------------------------------------------------------

// Plays badly on purpose: each frame the paddle runs to the far side from the
// ball, and the ball is served whenever it waits. Stops once `done` says so.
template <typename Done>
double dodge(BreakoutPreset& game, KeyActivityProvider& keys, const KeyboardModel& model,
             double t, Done done) {
    const RgbColor ball{255, 0, 255};
    const std::size_t left = *model.indexForKey("Left");
    const std::size_t right = *model.indexForKey("Right");
    const std::size_t space = *model.indexForKey("Space");
    KeyColorFrame frame(model.keyCount());
    for (int i = 0; i < 4000 && !done(); ++i, t += 0.05) {
        game.render(model, t, frame);
        std::size_t ball_x = 0;
        for (std::size_t k = 0; k < frame.size(); ++k) {
            const auto c = frame.color(k);
            if (c.r == ball.r && c.g == ball.g && c.b == ball.b) ball_x = model.gridCell(k).x;
        }
        const std::size_t away = ball_x < model.gridWidth() / 2 ? right : left;
        for (int n = 0; n < 16; ++n) keys.recordKeyPress(away);
        if (game.livesLeft() > 0) keys.recordKeyPress(space);
    }
    return t;
}

void testBreakoutLives(const KeyboardModel& model) {
    auto keys = std::make_shared<KeyActivityProvider>(model.keyCount(), 10.0);
    BreakoutPreset game;
    game.configure({{"lives", "2"}, {"restart_after", "0.5"}, {"color_ball", "#FF00FF"}});
    game.setKeyActivityProvider(keys);
    game.startGame(model);
    check(game.livesLeft() == 2, "breakout starts with `lives` balls");

    double t = dodge(game, *keys, model, 1.0, [&] { return game.livesLeft() == 0; });
    check(game.livesLeft() == 0, "breakout ends after losing every ball");

    // Let the loss pulse run out so the game restarts by itself.
    KeyColorFrame frame(model.keyCount());
    for (int i = 0; i < 20; ++i, t += 0.05) game.render(model, t, frame);
    check(game.livesLeft() == 2, "breakout restarts with a full set of lives");

    t = dodge(game, *keys, model, t, [&] { return game.livesLeft() < 2; });
    check(game.livesLeft() == 1, "losing one ball after a restart is not game over");

    // A restart with the serve key refills them too.
    game.configure({{"lives", "3"}});
    t = dodge(game, *keys, model, t, [&] { return game.livesLeft() == 0; });
    keys->recordKeyPress(*model.indexForKey("Space"));
    game.render(model, t, frame);
    check(game.livesLeft() == 3, "the serve key starts a new game with the current `lives`");
}

// --- matrix_rain -------------------------------------------------------------------

// Follows each lane's drop head from frame to frame. Returns how many one-key
// steps went the expected way (dx, dy) and how many went the opposite way.
std::pair<int, int> rainSteps(const PresetRegistry& registry, const KeyboardModel& model,
                              const std::string& direction, int dx, int dy) {
    auto rain = registry.create("matrix_rain");
    rain->configure({{"direction", direction}, {"density", "1"}, {"speed", "3"},
                     {"speed_variance", "0"}, {"tail", "1"}, {"color_head", "#FFFFFF"},
                     {"color_tail", "#002000"}, {"background", "#000000"}});
    const bool horizontal = dx != 0;
    const std::size_t lanes = horizontal ? model.gridHeight() : model.gridWidth();
    KeyColorFrame frame(model.keyCount());
    auto heads = [&] {
        // Position along each lane of its brightest key (the head), or -1.
        // Heads glide between keys, so they are a blend rather than pure
        // white; anything brighter than the dim tail counts.
        std::vector<int> out(lanes, -1);
        std::vector<int> best(lanes, 200);
        for (std::size_t k = 0; k < frame.size(); ++k) {
            if (model.keyLabels()[k] == "NAN") continue;
            const auto cell = model.gridCell(k);
            const std::size_t lane = horizontal ? cell.y : cell.x;
            const int b = brightness(frame.color(k));
            if (b > best[lane]) {
                best[lane] = b;
                out[lane] = static_cast<int>(horizontal ? cell.x : cell.y);
            }
        }
        return out;
    };
    const int forward = horizontal ? dx : dy;
    int with = 0, against = 0;
    rain->render(model, 1.0, frame);
    auto before = heads();
    for (int i = 1; i <= 100; ++i) {
        rain->render(model, 1.0 + i * 0.1, frame);  // 0.3 keys per frame
        const auto now = heads();
        for (std::size_t lane = 0; lane < lanes; ++lane) {
            if (before[lane] < 0 || now[lane] < 0) continue;
            const int moved = now[lane] - before[lane];
            if (moved == forward) ++with;
            if (moved == -forward) ++against;
        }
        before = now;
    }
    return {with, against};
}

void testMatrixRainDirections(const PresetRegistry& registry, const KeyboardModel& model) {
    const struct { const char* name; int dx, dy; } cases[] = {
        {"down", 0, 1}, {"up", 0, -1}, {"right", 1, 0}, {"left", -1, 0}};
    for (const auto& c : cases) {
        const auto [with, against] = rainSteps(registry, model, c.name, c.dx, c.dy);
        check(with > 10 && against == 0, std::string("matrix_rain ") + c.name + " moves " + c.name +
                                             " (" + std::to_string(with) + " steps, " +
                                             std::to_string(against) + " backwards)");
    }
}

// --- Described settings do something --------------------------------------------

void testNoDeadSettings(const PresetRegistry& registry) {
    // space_colonization used to parse these and never read them.
    const auto schema = registry.create("space_colonization")->describe();
    for (const char* dead : {"attractors", "thickness", "thickness_decay", "trigger_proximity", "interaction_mode"}) {
        const bool listed = std::any_of(schema.params.begin(), schema.params.end(),
                                        [&](const auto& p) { return p.key == dead; });
        check(!listed, std::string("space_colonization does not offer the unused `") + dead + "`");
    }
}

// --- Bad values ----------------------------------------------------------------------

// A typo in one number must not throw out of configure(): that rejects the
// whole config. Every numeric setting any effect describes is tried on every
// effect, so settings an effect reads but does not describe are covered when
// another effect describes the same name.
void testBadNumbers(const PresetRegistry& registry, const KeyboardModel& model) {
    std::set<std::string> numeric;
    for (const auto& id : registry.listPresetIds()) {
        for (const auto& p : registry.create(id)->describe().params) {
            if (p.type == ParamSpec::Type::Float || p.type == ParamSpec::Type::Int) numeric.insert(p.key);
        }
    }
    for (const char* extra : {"width", "height", "saturation", "value", "step_interval", "speed"}) numeric.insert(extra);

    for (const auto& id : registry.listPresetIds()) {
        for (const char* junk : {"abc", "", "1e999", "nan", "inf"}) {
            ParameterMap params;
            for (const auto& key : numeric) params[key] = junk;
            std::string error;
            try {
                auto preset = registry.create(id);
                preset->configure(params);
                KeyColorFrame frame(model.keyCount());
                preset->render(model, 1.0, frame);
                preset->render(model, 1.1, frame);
            } catch (const std::exception& ex) {
                error = ex.what();
            }
            check(error.empty(), id + " shrugs off numbers set to \"" + junk + "\"" +
                                     (error.empty() ? "" : " (" + error + ")"));
        }
    }

    // ...and the bad setting keeps its previous value, not some fallback.
    auto stars = registry.create("star_matrix");
    stars->configure({{"density", "0"}, {"background", "#000000"}});
    stars->configure({{"density", "lots"}});
    KeyColorFrame sky(model.keyCount());
    int lit = 0;
    for (double t = 0.0; t < 4.0; t += 0.1) {
        stars->render(model, t, sky);
        for (const auto& c : sky.colors()) lit += brightness(c) > 0;
    }
    check(lit == 0, "a bad number keeps the previous value (density stays 0, no stars)");
}

}  // namespace

int main(int argc, char** argv) {
    const fs::path tests = argc > 1 ? argv[1] : "tests";
    const KeyboardModel model = loadLayout(tests / ".." / "configs" / "example_layout.csv");
    const PresetRegistry registry = builtinPresets();

    testOrientation(registry, model);
    testStarMatrixDefault(registry, model);
    testReactionDiffusionHugeZoom(registry, model);
    testSystemMeterCustomCase(registry, model);
    testBreakoutLives(model);
    testMatrixRainDirections(registry, model);
    testNoDeadSettings(registry);
    testBadNumbers(registry, model);

    std::cout << (failures == 0 ? "\nAll checks passed.\n" : "\n" + std::to_string(failures) + " check(s) failed.\n");
    return failures == 0 ? 0 : 1;
}
