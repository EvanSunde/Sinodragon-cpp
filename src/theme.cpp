#include "keyboard_configurator/theme.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <random>
#include <regex>
#include <sstream>

#include "keyboard_configurator/color_ramp.hpp"

namespace kb::cfg {

namespace {

std::string hexOf(RgbColor c) {
    static const char* digits = "0123456789abcdef";
    std::string out = "#";
    for (int v : {c.r, c.g, c.b}) {
        out += digits[(v >> 4) & 15];
        out += digits[v & 15];
    }
    return out;
}

std::string trim(const std::string& s) {
    const auto b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return {};
    const auto e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

std::string envOr(const char* name, const std::string& fallback) {
    const char* v = std::getenv(name);
    return (v != nullptr && *v != '\0') ? std::string(v) : fallback;
}

double hueDistance(double a, double b) {
    const double d = std::fabs(a - b);
    return std::min(d, 360.0 - d);
}

}  // namespace

Theme Theme::fallback() {
    Theme t;
    t.roles_ = {{"primary", {0xd0, 0xbc, 0xff}},   {"secondary", {0xcc, 0xc2, 0xdc}},
                {"tertiary", {0xef, 0xb8, 0xc8}},  {"background", {0x14, 0x12, 0x18}},
                {"surface", {0x14, 0x12, 0x18}},   {"on_surface", {0xe6, 0xe0, 0xe9}}};
    t.derive();
    return t;
}

std::vector<std::string> Theme::candidatePaths() {
    const std::string home = envOr("HOME", "");
    const std::string state = envOr("XDG_STATE_HOME", home + "/.local/state");
    const std::string cache = envOr("XDG_CACHE_HOME", home + "/.cache");
    const std::string config = envOr("XDG_CONFIG_HOME", home + "/.config");
    return {
        config + "/sinodragon/theme.json",                 // a matugen template of your own
        state + "/quickshell/user/generated/colors.json",  // end-4 / illogical-impulse dots
        cache + "/matugen/colors.json",
        cache + "/wal/colors.json",                        // pywal
    };
}

std::optional<Theme> Theme::fromFile(const std::string& path, std::string* error) {
    std::string expanded = path;
    if (!expanded.empty() && expanded.front() == '~') {
        expanded = envOr("HOME", "") + expanded.substr(1);
    }
    std::ifstream in(expanded);
    if (!in) {
        if (error) *error = "cannot read " + expanded;
        return std::nullopt;
    }
    std::stringstream buffer;
    buffer << in.rdbuf();
    const std::string text = buffer.str();

    // Every "name": "#rrggbb" pair, at any depth: matugen's flat object,
    // pywal's "colors"/"special" groups, and most hand-written templates.
    Theme t;
    t.source_ = expanded;
    static const std::regex pair(R"re("([A-Za-z0-9_\-]+)"\s*:\s*"#([0-9a-fA-F]{6})")re");
    for (std::sregex_iterator it(text.begin(), text.end(), pair), end; it != end; ++it) {
        const std::string hex = (*it)[2].str();
        const auto v = std::stoul(hex, nullptr, 16);
        t.roles_[(*it)[1].str()] = {static_cast<std::uint8_t>(v >> 16),
                                    static_cast<std::uint8_t>((v >> 8) & 0xFF),
                                    static_cast<std::uint8_t>(v & 0xFF)};
    }
    if (t.roles_.size() < 3) {
        if (error) *error = expanded + " has no colours in it (expected \"name\": \"#rrggbb\" pairs)";
        return std::nullopt;
    }
    t.derive();
    return t;
}

void Theme::derive() {
    // Material roles when the file has them; otherwise pick them: the most
    // colourful colour leads, and the next one that is clearly a different
    // hue becomes the contrast. That covers pywal and plain palettes.
    auto lch = [](RgbColor c) { return oklch::fromRgb(c); };
    std::optional<oklch::Lch> primary, secondary, tertiary;
    if (auto it = roles_.find("primary"); it != roles_.end()) primary = lch(it->second);
    if (auto it = roles_.find("secondary"); it != roles_.end()) secondary = lch(it->second);
    if (auto it = roles_.find("tertiary"); it != roles_.end()) tertiary = lch(it->second);

    if (!primary) {
        std::vector<oklch::Lch> all;
        for (const auto& [name, c] : roles_) all.push_back(lch(c));
        std::sort(all.begin(), all.end(), [](const auto& a, const auto& b) { return a.C > b.C; });
        if (!all.empty()) primary = all.front();
        for (const auto& c : all) {
            if (!tertiary && hueDistance(c.h, primary->h) > 45.0 && c.C > 0.03) tertiary = c;
        }
        for (const auto& c : all) {
            if (!secondary && hueDistance(c.h, primary->h) > 10.0 &&
                (!tertiary || hueDistance(c.h, tertiary->h) > 10.0) && c.C > 0.03) {
                secondary = c;
            }
        }
    }
    const double hp = primary ? primary->h : 300.0;
    // A near-grey secondary has no real hue; use a close neighbour instead.
    const double hs = (secondary && secondary->C > 0.015) ? secondary->h : std::fmod(hp + 25.0, 360.0);
    // Material's tonal colours are deliberately muted, more so for a muted
    // wallpaper. Keep that character, within what LEDs need: below about
    // three quarters of full saturation an LED colour reads as off-white, so
    // a soft wallpaper gets 0.78 (sage green) and a vivid one up to 0.95.
    chroma_share_ = std::clamp(0.68 + 2.2 * (primary ? primary->C : 0.1), 0.78, 0.95);
    // A grey tertiary would give nothing to contrast with; use a split
    // complement of the primary instead.
    const double ht = (tertiary && tertiary->C > 0.02) ? tertiary->h : std::fmod(hp + 150.0, 360.0);

    hue_primary_ = hp;
    hue_secondary_ = hs;
    hue_tertiary_ = ht;
    deriveFromHues(hp, hs, ht, 0.0, false);
}

void Theme::deriveFromHues(double hp, double hs, double ht, double shift, bool mono) {
    auto wrap = [](double h) { return std::fmod(std::fmod(h, 360.0) + 360.0, 360.0); };
    hp = wrap(hp);
    hs = wrap(hs);
    ht = wrap(ht);
    const double c = chroma_share_;
    // Roles by job (the 60-30-10 rule): @accent leads, @accent2 is a close
    // neighbour for smooth gradients, @accent3 is the contrast, kept for small
    // highlights. Gradients built from lead + neighbour blend; two unrelated
    // hues side by side on 96 keys read as blocky patches instead.
    roles_["accent"] = oklch::vivid(0.70 + shift, hp, c);
    roles_["accent2"] = oklch::vivid(0.62 + shift, hs, c);
    // One hue only: the "contrast" colour is a lighter, softer shade of it.
    roles_["accent3"] = mono ? oklch::vivid(0.84 + shift, hp, 0.7 * c) : oklch::vivid(0.74 + shift, ht, c);
    roles_["deep"] = oklch::vivid(0.34 + shift * 0.5, hp, c);
    roles_["deep3"] = mono ? oklch::vivid(0.24, hp, c) : oklch::vivid(0.36 + shift * 0.5, ht, c);
    roles_["glow"] = oklch::vivid(0.90, hp, 0.55 * c);
    roles_["glow3"] = mono ? oklch::vivid(0.95, hp, 0.3 * c) : oklch::vivid(0.90, ht, 0.55 * c);
    roles_["bg"] = oklch::vivid(0.14, hp, 0.45 * c);
    roles_["ink"] = {0, 0, 0};
}

const std::vector<std::string>& Theme::harmonies() {
    static const std::vector<std::string> names = {"wallpaper", "analogous", "complementary",
                                                   "split", "triad", "mono", "random"};
    return names;
}

Theme Theme::variation(const std::string& harmony, unsigned seed) const {
    std::mt19937 rng(seed * 2654435761u + 0x9E3779B9u);
    auto uniform = [&](double lo, double hi) { return std::uniform_real_distribution<double>(lo, hi)(rng); };

    std::string rule = harmony;
    double base = hue_primary_ + uniform(-22.0, 22.0);
    if (rule == "random" || rule.empty()) {
        // Everything but "random" itself, and the lead hue roams: half the
        // time near the wallpaper, half anywhere on the wheel, so Randomize
        // still explores (warm, cool, anything) while the wallpaper keeps
        // pulling it home.
        rule = harmonies()[static_cast<std::size_t>(uniform(0.0, harmonies().size() - 1.0))];
        base = uniform(0.0, 1.0) < 0.5 ? hue_primary_ + uniform(-45.0, 45.0) : uniform(0.0, 360.0);
    }
    const double shift = uniform(-0.04, 0.04);
    // The neighbour that gradients blend into: always close to the lead.
    const double side = uniform(0.0, 1.0) < 0.5 ? -1.0 : 1.0;
    const double neighbour = base + side * uniform(18.0, 34.0);

    Theme out = *this;
    out.chroma_share_ = std::clamp(chroma_share_ + uniform(-0.06, 0.06), 0.74, 1.0);
    if (rule == "analogous") {
        out.deriveFromHues(base, neighbour, base - side * uniform(24.0, 40.0), shift, false);
    } else if (rule == "complementary") {
        out.deriveFromHues(base, neighbour, base + 180.0 + uniform(-10, 10), shift, false);
    } else if (rule == "split") {
        out.deriveFromHues(base, neighbour, base + 180.0 + side * uniform(25.0, 35.0), shift, false);
    } else if (rule == "triad") {
        out.deriveFromHues(base, neighbour, base + side * 120.0, shift, false);
    } else if (rule == "mono") {
        out.deriveFromHues(base, base, base, shift, true);
    } else {  // "wallpaper"
        out.deriveFromHues(hue_primary_ + uniform(-8, 8), hue_secondary_ + uniform(-8, 8),
                           hue_tertiary_ + uniform(-8, 8), shift, false);
    }
    return out;
}

ParameterMap Theme::palette(const std::string& effect, const std::string& lead) const {
    ParameterMap out = recipe(effect, lead);
    for (auto& [key, value] : out) {
        value = resolve(value);
    }
    return out;
}

std::optional<RgbColor> Theme::color(const std::string& name) const {
    if (auto it = roles_.find(name); it != roles_.end()) return it->second;
    return std::nullopt;
}

bool Theme::hasToken(const std::string& value) {
    return value.find('@') != std::string::npos;
}

std::string Theme::resolve(const std::string& value, std::vector<std::string>* unknown) const {
    if (!hasToken(value)) return value;
    std::string out;
    std::stringstream items(value);
    std::string item;
    bool first = true;
    while (std::getline(items, item, ',')) {
        item = trim(item);
        if (!item.empty() && item.front() == '@') {
            const std::string name = item.substr(1);
            if (auto c = color(name)) {
                item = hexOf(*c);
            } else {
                if (unknown) unknown->push_back(name);
                item = hexOf(roles_.at("accent"));
            }
        }
        if (!first) out += ',';
        out += item;
        first = false;
    }
    return out;
}

std::vector<std::pair<std::string, RgbColor>> Theme::ledColors() const {
    std::vector<std::pair<std::string, RgbColor>> out;
    for (const char* name : {"accent", "accent2", "accent3", "deep", "deep3", "glow", "glow3", "bg"}) {
        out.emplace_back(name, roles_.at(name));
    }
    return out;
}

ParameterMap Theme::recipe(const std::string& effect, const std::string& lead) {
    // Each effect's colours, picked for how that effect draws: a dark tinted
    // base so the LEDs have somewhere to fall to, the lead hue and its close
    // neighbour for anything that blends across the board, and the contrast
    // hue only where it lands on a few keys at a time -- reactions, sparks,
    // vine tips, the hottest keys.
    static const std::map<std::string, ParameterMap> recipes = {
        {"liquid_plasma", {{"colors", "@bg,@deep,@accent2,@accent"}}},
        {"smoke", {{"color_low", "@bg"}, {"color_high", "@accent"}}},
        {"reaction_diffusion", {{"color_a", "@bg"}, {"color_b", "@accent"}}},
        {"rainbow_wave", {{"tint", "@accent"}, {"tint_mix", "0.45"}}},
        {"star_matrix", {{"star", "@glow"}, {"background", "@bg"}}},
        {"doom_fire", {{"palette", "@ink,@deep,@accent2,@accent,@glow"}}},
        {"matrix_rain", {{"color_head", "@glow"}, {"color_tail", "@accent"}, {"background", "@bg"}}},
        {"lightning", {{"color_core", "@glow"}, {"color_glow", "@accent"}, {"background", "@bg"}}},
        {"fireworks", {{"palette", "@accent,@accent2,@accent3,@glow"}, {"background", "@bg"}}},
        {"typing_heatmap", {{"palette", "@bg,@deep,@accent,@accent3,@glow3"}}},
        {"space_colonization", {{"color_root", "@accent"}, {"color_tip", "@accent3"}}},
        {"reactive_ripple", {{"color", "@accent3"}, {"base_color", "@bg"}}},
        {"static_color", {{"color", "@accent"}}},
        {"key_map", {{"background", "@deep"}}},
        {"aurora", {{"colors", "@bg,@deep,@accent"}, {"crown", "@accent3"}}},
        {"pacifica", {{"colors", "@bg,@deep,@accent2,@accent"}, {"whitecap", "@glow"}}},
        {"breathing", {{"colors", "@accent,@accent2"}}},
        {"metaballs", {{"colors", "@accent,@accent2,@accent3"}, {"background", "@bg"}}},
        {"flow", {{"colors", "@accent,@accent2,@glow"}, {"background", "@bg"}}},
        {"web", {{"color", "@glow"}, {"core", "@accent3"}, {"background", "@bg"}}},
        {"audio", {{"colors", "@deep,@accent,@accent3"}, {"background", "@bg"}, {"peak", "@glow"}}},
    };
    const auto it = recipes.find(effect);
    if (it == recipes.end()) return {};
    if (lead != "tertiary") return it->second;

    // Lead with the tertiary instead: swap the two hue families.
    ParameterMap swapped = it->second;
    for (auto& [key, value] : swapped) {
        std::string out;
        std::stringstream items(value);
        std::string item;
        bool first = true;
        while (std::getline(items, item, ',')) {
            static const std::map<std::string, std::string> swap = {
                {"@accent", "@accent3"}, {"@accent3", "@accent"}, {"@deep", "@deep3"},
                {"@deep3", "@deep"},     {"@glow", "@glow3"},     {"@glow3", "@glow"}};
            if (auto s = swap.find(item); s != swap.end()) item = s->second;
            if (!first) out += ',';
            out += item;
            first = false;
        }
        value = out;
    }
    return swapped;
}

}  // namespace kb::cfg
