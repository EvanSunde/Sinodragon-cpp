// Checks the visual-quality fixes: perceptual colour ramps, effects laid out
// on the physical board, plasma using its whole palette, the starfield, and
// exactly-once game input.

#include <algorithm>
#include <cmath>
#include <iostream>
#include <memory>
#include <string>

#include "keyboard_configurator/color_ramp.hpp"
#include "keyboard_configurator/config_loader.hpp"
#include "keyboard_configurator/game_preset.hpp"
#include "keyboard_configurator/key_color_frame.hpp"
#include "keyboard_configurator/liquid_plasma_preset.hpp"
#include "keyboard_configurator/preset_registry.hpp"
#include "keyboard_configurator/rainbow_wave_preset.hpp"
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
int chroma(RgbColor c) {
    return std::max({c.r, c.g, c.b}) - std::min({c.r, c.g, c.b});
}

}  // namespace

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "tests";
    PresetRegistry registry;
    registry.registerPreset("chroma", [] { return std::make_unique<StaticColorPreset>(); });
    ConfigLoader loader(registry);
    RuntimeConfig config = loader.loadFromFile(dir + "/chroma_keycodes.toml");
    const KeyboardModel& model = config.model;
    auto key = [&](const char* label) { return *model.indexForKey(label); };

    std::cout << "colour ramps\n";
    {
        const RgbColor red{200, 30, 0}, green{0, 180, 20};
        ColorRamp ramp({red, green});
        check(ramp.at(0.0) == red && ramp.at(1.0) == green, "ends are the configured colours");
        const RgbColor perceptual = ramp.at(0.5);
        const RgbColor naive = mixColors(red, green, 0.5);
        check(chroma(perceptual) > chroma(naive) + 15,
              "red->green midpoint stays saturated (chroma " + std::to_string(chroma(perceptual)) +
                  " vs naive " + std::to_string(chroma(naive)) + ")");
        check(luma(perceptual) > luma(naive), "...and does not sag darker than the ends");
    }

    std::cout << "physical layout\n";
    {
        const KeyPositions p = physicalKeyPositions(model);
        check(p.x[key("Esc")] == 0.0 && p.y[key("Esc")] == 0.0, "Esc is the top-left corner");
        check(p.x[key("Ctrl")] == 0.0 && p.y[key("Ctrl")] > 0.3, "Ctrl is below it, not beside it");
        check(p.x[key("Del")] == 1.0, "Del is at the right edge");
        check(std::fabs(p.height - 5.0 / 15.0) < 1e-9, "a 16x6 board is a third as tall as wide");
    }

    std::cout << "rainbow_wave\n";
    {
        RainbowWavePreset rainbow;
        rainbow.configure({{"scale", "0.1"}});
        KeyColorFrame frame(model.keyCount());
        rainbow.render(model, 1.0, frame);
        check(frame.color(key("Esc")) == frame.color(key("Ctrl")),
              "a left-to-right wave colours a whole column alike");
        check(!(frame.color(key("Esc")) == frame.color(key("F1"))), "...and changes across columns");
        rainbow.configure({{"scale", "0.1"}, {"angle", "90"}});
        rainbow.render(model, 1.0, frame);
        const RgbColor esc = frame.color(key("Esc")), del = frame.color(key("Del"));
        check(esc == del, "angle = 90 runs top to bottom instead (Esc " + std::to_string(esc.r) + "," +
                              std::to_string(esc.g) + "," + std::to_string(esc.b) + " Del " +
                              std::to_string(del.r) + "," + std::to_string(del.g) + "," +
                              std::to_string(del.b) + ")");
    }

    std::cout << "liquid_plasma\n";
    {
        // liquid_n's palette: black, two dark reds, orange. The orange end
        // used to almost never show.
        LiquidPlasmaPreset plasma;
        plasma.configure({{"colors", "#000000,#330000,#FF4500"}, {"scale", "2.0"},
                          {"speed", "0.2"}, {"wave_complexity", "2"}, {"reactive", "false"}});
        KeyColorFrame frame(model.keyCount());
        int bright = 0, dark = 0, total = 0;
        for (int f = 0; f < 200; ++f) {
            plasma.render(model, f * 0.37, frame);
            for (std::size_t k = 0; k < model.keyCount(); ++k) {
                const RgbColor c = frame.color(k);
                if (c.r > 160) ++bright;
                if (luma(c) < 4.0) ++dark;
                ++total;
            }
        }
        const double bright_share = 100.0 * bright / total;
        const double dark_share = 100.0 * dark / total;
        check(bright_share > 8.0, "the bright end of the palette shows (" +
                                      std::to_string(static_cast<int>(bright_share)) + "% of keys)");
        check(dark_share > 8.0, "so does the dark end (" +
                                    std::to_string(static_cast<int>(dark_share)) + "%)");
    }

    std::cout << "star_matrix\n";
    {
        StarMatrixPreset stars;
        stars.configure({{"density", "0.15"}, {"reactive", "false"}});
        KeyColorFrame frame(model.keyCount());
        double lit = 0, samples = 0;
        int distinct_peaks = 0;
        for (int f = 0; f < 300; ++f) {
            stars.render(model, 3.0 + f * 0.1, frame);
            for (std::size_t k = 0; k < model.keyCount(); ++k) {
                if (luma(frame.color(k)) > 60.0) ++lit;
                ++samples;
            }
        }
        const double share = lit / samples;
        check(share > 0.04 && share < 0.3, "about `density` of keys are lit (" +
                                               std::to_string(static_cast<int>(share * 100)) + "%)");
        // Stars differ in brightness rather than all peaking at full white.
        double lo = 255, hi = 0;
        for (int f = 0; f < 300; ++f) {
            stars.render(model, 50.0 + f * 0.05, frame);
            for (std::size_t k = 0; k < model.keyCount(); ++k) {
                const double l = luma(frame.color(k));
                if (l > 100) {
                    lo = std::min(lo, l);
                    hi = std::max(hi, l);
                    ++distinct_peaks;
                }
            }
        }
        check(distinct_peaks > 0 && hi - lo > 40.0, "stars vary in brightness");
        KeyColorFrame a(model.keyCount()), b(model.keyCount());
        stars.render(model, 7.25, a);
        StarMatrixPreset again;
        again.configure({{"density", "0.15"}, {"reactive", "false"}});
        again.render(model, 7.25, b);
        bool same = true;
        for (std::size_t k = 0; k < model.keyCount(); ++k) same &= a.color(k) == b.color(k);
        check(same, "frame-rate independent: a frame depends only on its time");
    }

    std::cout << "game input\n";
    {
        auto bus = std::make_shared<KeyActivityProvider>(model.keyCount());
        GameInput input;
        input.attach(bus);
        bus->recordKeyPress(key("G"));
        bus->recordKeyPress(key("H"));
        check(input.pollIndices(model).size() == 2, "every press is delivered");
        check(input.pollIndices(model).empty(), "...exactly once");
    }

    std::cout << (failures == 0 ? "all passed\n" : std::to_string(failures) + " failed\n");
    return failures == 0 ? 0 : 1;
}
