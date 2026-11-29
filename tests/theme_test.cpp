// Wallpaper colours: reading matugen/pywal files, turning pastels into LED
// colours, @tokens, per-effect recipes, harmony-based palettes, and the
// loader applying all of it.

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <set>
#include <sstream>
#include <string>

#include "keyboard_configurator/color_ramp.hpp"
#include "keyboard_configurator/config_loader.hpp"
#include "keyboard_configurator/preset_registry.hpp"
#include "keyboard_configurator/static_color_preset.hpp"
#include "keyboard_configurator/theme.hpp"
#include "keyboard_configurator/night_light.hpp"
#include <ctime>

using namespace kb::cfg;

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
    std::cout << (ok ? "  ok   " : "  FAIL ") << what << '\n';
    if (!ok) ++failures;
}

std::string write(const std::string& path, const std::string& text) {
    std::ofstream(path) << text;
    return path;
}

double chroma(RgbColor c) { return oklch::fromRgb(c).C; }
double hue(RgbColor c) { return oklch::fromRgb(c).h; }
double hueGap(double a, double b) {
    const double d = std::fabs(a - b);
    return std::min(d, 360.0 - d);
}

}  // namespace

int main(int argc, char** argv) {
    const std::string dir = std::filesystem::absolute(argc > 1 ? argv[1] : "tests").string();
    const std::string tmp = std::string(std::getenv("TMPDIR") ? std::getenv("TMPDIR") : "/tmp");

    std::cout << "reading theme files\n";
    // A trimmed matugen colors.json (a violet wallpaper).
    const std::string matugen = write(tmp + "/sino_theme_matugen.json", R"({
  "background": "#141218", "primary": "#d1bcff", "secondary": "#cec0ec",
  "tertiary": "#f6bc72", "primary_container": "#553896", "surface": "#141218"
})");
    std::string error;
    const auto theme = Theme::fromFile(matugen, &error);
    check(theme.has_value(), "matugen colors.json loads" + (error.empty() ? "" : ": " + error));
    if (!theme) return 1;
    check(theme->color("primary_container").has_value(), "its own roles are kept (@primary_container)");

    const std::string pywal = write(tmp + "/sino_theme_pywal.json", R"({
  "special": {"background": "#0b0d10", "foreground": "#c5c8c6"},
  "colors": {"color0": "#0b0d10", "color1": "#d0503c", "color2": "#3c8d5a",
             "color3": "#e0b040", "color4": "#4068c0", "color5": "#a050b0"}
})");
    const auto wal = Theme::fromFile(pywal, &error);
    check(wal.has_value() && wal->color("accent").has_value(), "a pywal file loads and gets LED colours");
    check(!Theme::fromFile(tmp + "/sino_theme_missing.json", &error), "a missing file is reported, not thrown");

    std::cout << "LED colours\n";
    const RgbColor pastel = *theme->color("primary");
    const RgbColor accent = *theme->color("accent");
    check(chroma(accent) > chroma(pastel) * 1.5, "the pastel primary becomes a vivid accent");
    check(hueGap(hue(accent), hue(pastel)) < 6.0, "...keeping its hue");
    check(hueGap(hue(*theme->color("accent3")), hue(*theme->color("tertiary"))) < 6.0,
          "@accent3 follows the tertiary");
    const RgbColor bg = *theme->color("bg");
    check(bg.r + bg.g + bg.b < 90 && !(bg.r == bg.g && bg.g == bg.b), "@bg is near-black with a tint");

    std::cout << "tokens and recipes\n";
    std::vector<std::string> unknown;
    const std::string resolved = theme->resolve("@bg, @accent,#123456", &unknown);
    check(resolved.find('@') == std::string::npos && resolved.find("#123456") != std::string::npos,
          "@tokens become colours, plain colours stay");
    (void)theme->resolve("@nope", &unknown);
    check(unknown.size() == 1 && unknown[0] == "nope", "an unknown token is reported");
    check(!Theme::recipe("liquid_plasma", "primary").empty() && Theme::recipe("system_meter", "").empty(),
          "recipes exist for colour effects, not for meters");
    const auto led = Theme::recipe("static_color", "tertiary");
    check(led.at("color") == "@accent3", "lead = tertiary swaps the hues");

    std::cout << "palettes\n";
    const ParameterMap a = theme->variation("triad", 5).palette("liquid_plasma");
    const ParameterMap b = theme->variation("triad", 5).palette("liquid_plasma");
    const ParameterMap c = theme->variation("triad", 6).palette("liquid_plasma");
    check(a == b, "the same seed gives the same palette");
    check(a != c, "a different seed gives a different one");
    {
        const Theme comp = theme->variation("complementary", 1);
        const double gap = hueGap(hue(*comp.color("accent")), hue(*comp.color("accent3")));
        check(gap > 150.0, "complementary puts the two hues opposite (" + std::to_string(int(gap)) + " deg)");
        const Theme mono = theme->variation("mono", 1);
        check(hueGap(hue(*mono.color("accent")), hue(*mono.color("accent3"))) < 8.0, "mono keeps one hue");
        const Theme near = theme->variation("analogous", 3);
        check(hueGap(hue(*near.color("accent")), hue(*theme->color("accent"))) <= 23.0,
              "palettes stay near the wallpaper's own hue");
    }
    std::set<std::string> seen;
    for (unsigned s = 0; s < 12; ++s) seen.insert(theme->variation("random", s).palette("smoke").at("color_high"));
    check(seen.size() >= 10, "random gives real variety (" + std::to_string(seen.size()) + "/12 distinct)");

    std::cout << "LED-friendly palettes\n";
    {
        // Gradients blend the lead hue into a close neighbour; the contrast
        // hue never sits inside a smooth gradient (that read as blocky).
        bool smooth = true;
        for (const auto& harmony : Theme::harmonies()) {
            for (unsigned s = 0; s < 20; ++s) {
                const std::string colors = theme->variation(harmony, s).palette("liquid_plasma").at("colors");
                std::vector<RgbColor> stops;
                std::stringstream in(colors);
                for (std::string item; std::getline(in, item, ',');) stops.push_back(color::hex(item));
                if (stops.size() == 4 && hueGap(hue(stops[2]), hue(stops[3])) > 40.0) smooth = false;
            }
        }
        check(smooth, "plasma gradients blend neighbouring hues for every harmony");

        // A muted wallpaper stays soft (but still a colour); a vivid one is vivid.
        const std::string sage = write(tmp + "/sino_theme_sage.json",
            R"({"primary": "#b4cdb9", "secondary": "#bfc9bf", "tertiary": "#e7bcbf", "background": "#121412"})");
        const std::string neon = write(tmp + "/sino_theme_neon.json",
            R"({"primary": "#00e070", "secondary": "#40c080", "tertiary": "#ff4080", "background": "#000000"})");
        const auto soft = Theme::fromFile(sage, nullptr);
        const auto loud = Theme::fromFile(neon, nullptr);
        if (soft && loud) {
            const double cs = chroma(*soft->color("accent")), cl = chroma(*loud->color("accent"));
            check(cs < cl, "a muted wallpaper gives softer LED colours than a vivid one");
            check(cs > 0.12, "...but still clearly a colour, not off-white (C " + std::to_string(cs) + ")");
        }
        std::remove(sage.c_str());
        std::remove(neon.c_str());

        // Randomize roams the wheel, not just the wallpaper's corner of it.
        double lo = 360, hi = 0;
        for (unsigned s = 0; s < 60; ++s) {
            const double h = hue(*theme->variation("random", s).color("accent"));
            const double rel = std::fmod(h - hue(*theme->color("accent")) + 540.0, 360.0) - 180.0;
            lo = std::min(lo, rel);
            hi = std::max(hi, rel);
        }
        check(hi - lo > 200.0, "random explores far from the wallpaper hue too (span " +
                                   std::to_string(int(hi - lo)) + " deg)");
    }

    std::cout << "app rules\n";
    check(windowClassMatches("*.exe", "DeadCells.exe") && windowClassMatches("*.EXE", "hades.exe"),
          "*.exe matches Wine games in any case");
    check(windowClassMatches("steam_app_*", "steam_app_588650") && windowClassMatches("steam_app_*", "steam_app_default"),
          "steam_app_* matches Proton and umu games");
    check(windowClassMatches("*deadcells*", "deadcells.exe") && !windowClassMatches("*deadcells*", "kitty"),
          "a substring glob finds one game");
    check(windowClassMatches("kitty", "kitty") && !windowClassMatches("kitty", "Kitty"),
          "a plain class is still an exact match");

    std::cout << "night light\n";
    {
        double warm[3], day[3];
        NightLight::kelvinToRgb(3200, warm);
        NightLight::kelvinToRgb(6500, day);
        check(warm[0] == 1.0 && warm[2] < 0.7 && warm[1] > warm[2], "3200 K is warm amber: red full, blue held back");
        check(day[0] > 0.95 && day[2] > 0.9, "6500 K is close to neutral white");
        NightLight n;
        NightConfig c;
        c.latitude = 27.68;  // Kathmandu: the sun rises around 06:30 and sets near 17:10 in late November
        c.longitude = 85.31;
        c.mode = "auto";
        n.configure(c);
        std::time_t rise = 0, set = 0;
        n.sunTimes(std::time(nullptr), rise, set);
        check(n.strength(rise + 3 * 3600) < 0.001, "auto: no change in daylight");
        check(n.strength(set + 2 * 3600) > 0.999, "auto: full night light after dusk");
        const double dusk = n.strength(set);
        check(dusk > 0.3 && dusk < 0.7, "auto: halfway at sunset, fading over dusk");
        double m[3];
        n.multipliers(1.0, m);
        check(m[2] < m[0] && m[0] <= 0.8 + 1e-9, "at night: warmer and dimmer, never bluer");
        c.mode = "off";
        n.configure(c);
        check(n.strength(set + 2 * 3600) == 0.0, "off means off");
    }

    std::cout << "config loader\n";
    {
        PresetRegistry registry;
        registry.registerPreset("chroma", [] { return std::make_unique<StaticColorPreset>(); });
        registry.registerPreset("static_color", [] { return std::make_unique<StaticColorPreset>(); });
        ConfigLoader loader(registry);
        const std::string cfg = write(tmp + "/sino_theme_cfg.toml",
            "[device]\n  name = \"test\"\n  layout = \"" + dir + "/../configs/example_layout.csv\"\n"
            "  transport = \"logging\"\n"
            "  color_balance = [1.0, 0.9, 0.7]\n  gamma = 2.0\n"
            "[theme]\n  source = \"" + matugen + "\"\n"
            "[hypr]\n  enabled = false\n"
            "[[profiles.a.layers]]\n  type = \"static_color\"\n  theme = true\n"
            "[[profiles.b.layers]]\n  type = \"static_color\"\n  theme = true\n  color = \"#010203\"\n"
            "[[profiles.c.layers]]\n  type = \"static_color\"\n  color = \"@deep3\"\n");
        RuntimeConfig config = loader.loadFromFile(cfg);
        check(config.theme_source == matugen && config.theme_used, "[theme] source is loaded and marked in use");
        check(config.color_balance[2] == 0.7 && config.gamma == 2.0, "[device] color_balance and gamma are read");
        check(config.preset_parameters.size() >= 3, "all three themed layers load");
        if (config.preset_parameters.size() >= 3) {
            check(config.preset_parameters[0].at("color") == theme->resolve("@accent"),
                  "theme = true fills in the recipe");
            check(config.preset_parameters[1].at("color") == "#010203", "...but a layer's own colour wins");
            check(config.preset_parameters[2].at("color") == theme->resolve("@deep3"), "@tokens resolve");
            check(!config.preset_parameters[0].count("theme"), "the theme key is not passed to the effect");
        }
        const std::string broken = write(tmp + "/sino_theme_cfg2.toml",
            "[device]\n  name = \"test\"\n  layout = \"" + dir + "/../configs/example_layout.csv\"\n"
            "  transport = \"logging\"\n[theme]\n  source = \"/nonexistent/colors.json\"\n"
            "[[profiles.a.layers]]\n  type = \"static_color\"\n  color = \"@accent\"\n");
        bool loaded = false;
        try {
            RuntimeConfig fallback = loader.loadFromFile(broken);
            loaded = fallback.theme_source.empty() && !fallback.warnings.empty();
        } catch (...) {
        }
        check(loaded, "a missing theme file falls back with a warning instead of failing the config");
    }

    for (const char* f : {"/sino_theme_matugen.json", "/sino_theme_pywal.json", "/sino_theme_cfg.toml",
                          "/sino_theme_cfg2.toml"}) {
        std::remove((tmp + f).c_str());
    }
    std::cout << (failures == 0 ? "all passed\n" : std::to_string(failures) + " failed\n");
    return failures == 0 ? 0 : 1;
}
