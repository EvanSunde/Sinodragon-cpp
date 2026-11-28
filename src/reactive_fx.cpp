#include "keyboard_configurator/reactive_fx.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

#include "keyboard_configurator/game_preset.hpp"

namespace kb::cfg {

namespace {

constexpr std::size_t kMaxImpacts = 96;
// Below this a key's added light is invisible after 8-bit rounding.
constexpr double kVisible = 0.004;

std::string lower(std::string text) {
    for (char& ch : text) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return text;
}

bool parseFlag(const std::string& text, bool fallback) {
    const std::string v = lower(text);
    if (v == "1" || v == "true" || v == "yes" || v == "on") return true;
    if (v == "0" || v == "false" || v == "no" || v == "off") return false;
    return fallback;
}

double parseNumber(const ParameterMap& params, const char* key, double fallback, double lo,
                   double hi) {
    const auto it = params.find(key);
    if (it == params.end()) {
        return fallback;
    }
    try {
        return std::clamp(std::stod(it->second), lo, hi);
    } catch (...) {
        return fallback;
    }
}

// Cheap, stable per-(press, key) randomness for sparkle: the same press always
// lights the same keys, so a sparkle does not flicker from frame to frame.
double hash01(std::uint64_t a, std::uint64_t b) {
    std::uint64_t x = a * 0x9E3779B97F4A7C15ull ^ (b + 0x632BE59BD9B4E019ull);
    x ^= x >> 31;
    x *= 0xBF58476D1CE4E5B9ull;
    x ^= x >> 29;
    return static_cast<double>(x & 0xFFFFFF) / static_cast<double>(0x1000000);
}

RgbColor hsv(double h, double s, double v) {
    h = std::fmod(h, 360.0);
    if (h < 0.0) h += 360.0;
    const double c = v * s;
    const double x = c * (1.0 - std::fabs(std::fmod(h / 60.0, 2.0) - 1.0));
    const double m = v - c;
    double r = 0, g = 0, b = 0;
    if (h < 60) { r = c; g = x; }
    else if (h < 120) { r = x; g = c; }
    else if (h < 180) { g = c; b = x; }
    else if (h < 240) { g = x; b = c; }
    else if (h < 300) { r = x; b = c; }
    else { r = c; b = x; }
    auto to8 = [m](double ch) {
        return static_cast<std::uint8_t>(std::clamp(std::lround((ch + m) * 255.0), 0L, 255L));
    };
    return {to8(r), to8(g), to8(b)};
}

}  // namespace

ReactiveFx::ReactiveFx() : ReactiveFx(Defaults{}) {}

ReactiveFx::ReactiveFx(Defaults defaults) : defaults_(defaults) {
    configure({});
}

ReactiveFx::Style ReactiveFx::parseStyle(const std::string& text, Style fallback) {
    const std::string v = lower(text);
    if (v == "glow") return Style::Glow;
    if (v == "ripple" || v == "ring") return Style::Ripple;
    if (v == "splash") return Style::Splash;
    if (v == "sparkle" || v == "sparks") return Style::Sparkle;
    if (v == "none" || v == "native") return Style::None;
    return fallback;
}

RgbColor ReactiveFx::brightest(const std::vector<RgbColor>& palette, RgbColor fallback) {
    RgbColor best = fallback;
    int best_luma = -1;
    for (const auto& c : palette) {
        const int luma = 2 * c.r + 5 * c.g + c.b;
        if (luma > best_luma) {
            best_luma = luma;
            best = c;
        }
    }
    return best;
}

void ReactiveFx::configure(const ParameterMap& params) {
    // Setting any reactive_* key is a clear sign the reaction is wanted; it
    // used to be silently ignored unless `reactive = true` was there too.
    bool mentions_reactive = false;
    for (const auto& [key, value] : params) {
        if (key.rfind("reactive_", 0) == 0) {
            mentions_reactive = true;
            break;
        }
    }
    enabled_ = defaults_.enabled || mentions_reactive;
    if (const auto it = params.find("reactive"); it != params.end()) {
        enabled_ = parseFlag(it->second, enabled_);
    }

    style_ = defaults_.style;
    if (const auto it = params.find("reactive_style"); it != params.end()) {
        style_ = parseStyle(it->second, style_);
    }

    color_mode_ = ColorMode::Auto;
    if (const auto it = params.find("reactive_color"); it != params.end()) {
        const std::string v = lower(it->second);
        if (v == "rainbow") {
            color_mode_ = ColorMode::Rainbow;
        } else if (v != "auto" && !v.empty() && v.front() == '#') {
            color_mode_ = ColorMode::Fixed;
            fixed_color_ = color::hex(it->second, fixed_color_);
        }
    }

    size_ = parseNumber(params, "reactive_size", defaults_.size, 0.3, 16.0);
    speed_ = parseNumber(params, "reactive_speed", defaults_.speed, 0.5, 60.0);
    decay_ = parseNumber(params, "reactive_decay", defaults_.decay, 0.05, 10.0);
    intensity_ = parseNumber(params, "reactive_intensity", defaults_.intensity, 0.0, 2.0);
    hold_ = defaults_.hold;
    if (const auto it = params.find("reactive_hold"); it != params.end()) {
        hold_ = parseFlag(it->second, hold_);
    }
}

void ReactiveFx::attach(KeyActivityProviderPtr provider) {
    provider_ = std::move(provider);
    // Start from now: presses made before this layer existed are not ours.
    cursor_ = provider_ ? provider_->latestSequence() : 0;
    impacts_.clear();
    held_.clear();
    active_.store(false);
}

double ReactiveFx::now() const {
    return provider_ ? provider_->nowSeconds() : 0.0;
}

void ReactiveFx::buildGeometry(const KeyboardModel& model) {
    GameBoard board;
    board.build(model);
    const std::size_t total = model.keyCount();
    xs_.assign(total, 0.0);
    ys_.assign(total, 0.0);
    placed_.assign(total, false);
    board_w_ = board.width();
    board_h_ = board.height();
    for (int y = 0; y < board_h_; ++y) {
        for (int x = 0; x < board_w_; ++x) {
            if (const auto key = board.index(x, y); key && *key < total) {
                xs_[*key] = x;
                ys_[*key] = y;
                placed_[*key] = true;
            }
        }
    }
    geometry_keys_ = total;
}

bool ReactiveFx::position(std::size_t key, double& x, double& y) const {
    if (key >= placed_.size() || !placed_[key]) {
        return false;
    }
    x = xs_[key];
    y = ys_[key];
    return true;
}

double ReactiveFx::lifetime() const {
    // exp(-5) is under 1%: gone, even at intensity 2.
    double life = decay_ * 5.0;
    if (style_ == Style::Ripple || style_ == Style::Splash) {
        const double diagonal = std::hypot(board_w_, board_h_);
        life = std::max(life, std::min(decay_ * 8.0, (diagonal + size_) / speed_));
    }
    if (style_ == Style::Sparkle) {
        life += 0.35;  // the last sparks start late
    }
    return life;
}

std::vector<KeyActivityProvider::Event> ReactiveFx::update(const KeyboardModel& model) {
    if (!enabled_ || !provider_) {
        active_.store(false);
        return {};
    }
    if (geometry_keys_ != model.keyCount()) {
        buildGeometry(model);
    }

    auto events = provider_->eventsSince(cursor_);
    for (const auto& ev : events) {
        impacts_.push_back(Impact{ev.key_index, ev.time_seconds, ev.sequence});
    }
    if (impacts_.size() > kMaxImpacts) {
        impacts_.erase(impacts_.begin(),
                       impacts_.begin() + static_cast<std::ptrdiff_t>(impacts_.size() - kMaxImpacts));
    }

    const double t = provider_->nowSeconds();
    const double life = lifetime();
    impacts_.erase(std::remove_if(impacts_.begin(), impacts_.end(),
                                  [&](const Impact& i) { return t - i.born > life; }),
                   impacts_.end());

    held_.clear();
    if (hold_) {
        held_ = provider_->heldKeys();
    }
    active_.store(style_ != Style::None && intensity_ > 0.0 && (!impacts_.empty() || !held_.empty()));
    return events;
}

RgbColor ReactiveFx::impactColor(const Impact& impact, RgbColor accent) const {
    switch (color_mode_) {
        case ColorMode::Fixed:
            return fixed_color_;
        case ColorMode::Rainbow:
            // Golden-angle steps: consecutive presses land far apart in hue.
            return hsv(static_cast<double>(impact.sequence) * 137.508, 0.85, 1.0);
        case ColorMode::Auto:
        default:
            return accent;
    }
}

void ReactiveFx::apply(KeyColorFrame& frame, RgbColor accent) const {
    if (!enabled_ || !provider_ || style_ == Style::None || intensity_ <= 0.0) {
        return;
    }
    if (impacts_.empty() && held_.empty()) {
        return;
    }
    const std::size_t total = std::min(frame.size(), placed_.size());
    std::vector<double> amount(total, 0.0);
    std::vector<double> red(total, 0.0), green(total, 0.0), blue(total, 0.0);

    auto deposit = [&](std::size_t k, double a, RgbColor c) {
        if (a <= 0.0) return;
        amount[k] += a;
        red[k] += a * c.r;
        green[k] += a * c.g;
        blue[k] += a * c.b;
    };

    const double t = provider_->nowSeconds();
    const double size = std::max(0.3, size_);
    const double two_sigma2 = 2.0 * size * size;
    const double ring_width = std::max(0.6, size * 0.55);

    for (const Impact& impact : impacts_) {
        double ox = 0.0, oy = 0.0;
        if (!position(impact.key, ox, oy)) {
            continue;
        }
        const double age = std::max(0.0, t - impact.born);
        const double envelope = std::exp(-age / decay_);
        const RgbColor c = impactColor(impact, accent);
        const double radius = speed_ * age;

        for (std::size_t k = 0; k < total; ++k) {
            if (!placed_[k]) continue;
            const double dx = xs_[k] - ox;
            const double dy = ys_[k] - oy;
            const double d2 = dx * dx + dy * dy;
            double a = 0.0;

            switch (style_) {
                case Style::Glow:
                    if (d2 < two_sigma2 * 4.0) {
                        a = envelope * std::exp(-d2 / two_sigma2);
                    }
                    break;
                case Style::Ripple: {
                    const double d = std::sqrt(d2);
                    const double ring = std::max(0.0, 1.0 - std::fabs(d - radius) / ring_width);
                    // Fade with distance as well as time, so the ring thins out
                    // as it spreads instead of hitting the board edge at full.
                    a = ring * envelope / (1.0 + 0.08 * d);
                    if (d2 < 0.25) {
                        a += std::exp(-age / 0.12);  // a crisp flash on the key itself
                    }
                    break;
                }
                case Style::Splash: {
                    const double d = std::sqrt(d2);
                    const double core = std::exp(-d2 / (two_sigma2 * 0.5));
                    const double ring = std::max(0.0, 1.0 - std::fabs(d - radius) / ring_width);
                    a = envelope * (core + 0.7 * ring / (1.0 + 0.1 * d));
                    break;
                }
                case Style::Sparkle: {
                    if (d2 > (size * 1.6) * (size * 1.6) + 0.01) break;
                    const bool origin = d2 < 0.25;
                    if (!origin && hash01(impact.sequence, k) > 0.45) break;
                    const double d = std::sqrt(d2);
                    const double delay =
                        origin ? 0.0 : (0.05 + 0.3 * hash01(impact.sequence + 7, k)) * (d / size);
                    const double local = age - delay;
                    if (local < 0.0) break;
                    const double twinkle = 0.75 + 0.25 * std::cos(local * 40.0 + k);
                    a = std::exp(-local / (decay_ * 0.6)) * (origin ? 1.0 : twinkle);
                    break;
                }
                case Style::None:
                    break;
            }
            deposit(k, a * intensity_, c);
        }
    }

    if (!held_.empty()) {
        // A held key keeps a steady glow; useful for WASD and modifiers.
        const RgbColor c = color_mode_ == ColorMode::Fixed ? fixed_color_ : accent;
        for (std::size_t key : held_) {
            if (key < total) {
                const double floor = 0.6 * intensity_;
                if (amount[key] < floor) {
                    deposit(key, floor - amount[key], c);
                }
            }
        }
    }

    for (std::size_t k = 0; k < total; ++k) {
        const double a = amount[k];
        if (a <= kVisible) continue;
        const double inv = 1.0 / a;
        const double strength = std::min(1.0, a);
        const RgbColor light{
            static_cast<std::uint8_t>(std::clamp(red[k] * inv * strength, 0.0, 255.0)),
            static_cast<std::uint8_t>(std::clamp(green[k] * inv * strength, 0.0, 255.0)),
            static_cast<std::uint8_t>(std::clamp(blue[k] * inv * strength, 0.0, 255.0)),
        };
        frame.setColor(k, blendColors(frame.color(k), light, BlendMode::Screen));
    }
}

void ReactiveFx::extendSchema(EffectSchema& schema, const std::vector<std::string>& covered) const {
    static const char* kShared[] = {"reactive", "reactive_style", "reactive_color", "reactive_size",
                                    "reactive_speed", "reactive_decay", "reactive_intensity", "reactive_hold"};
    auto shared = [](const std::string& key) {
        for (const char* k : kShared) {
            if (key == k) return true;
        }
        return false;
    };
    std::vector<ParamSpec> own;
    for (auto& p : schema.params) {
        if (shared(p.key)) continue;
        if (p.group == "Reactive") p.group = "Own reaction";
        own.push_back(std::move(p));
    }
    schema.params = std::move(own);

    const char* style = "glow";
    switch (defaults_.style) {
        case Style::None: style = "none"; break;
        case Style::Glow: style = "glow"; break;
        case Style::Ripple: style = "ripple"; break;
        case Style::Splash: style = "splash"; break;
        case Style::Sparkle: style = "sparkle"; break;
    }
    const std::string g = "Reacting to typing";
    std::vector<ParamSpec> add = {
        schema::flag("reactive", defaults_.enabled,
                     "Light up keys as you press them. Off = the effect ignores typing entirely. "
                     "Changing any other reaction setting switches this on."),
        schema::choice("reactive_style", {"glow", "ripple", "splash", "sparkle", "none"}, style,
                       "How a press looks: glow lights the key and its neighbours, ripple sends a ring "
                       "outward, splash does both, sparkle scatters twinkles around it. None keeps only "
                       "the effect's own reaction (fire flaring, rain dropping)."),
        schema::choice("reactive_color", {"auto", "rainbow"}, "auto",
                       "Colour of the light. Auto uses the effect's brightest colour, rainbow picks a new "
                       "hue for every press, or give a colour like #FF8800.")
            .openEnum(),
        schema::real("reactive_size", 0.3, 16.0, 0.1, defaults_.size,
                     "How far the light reaches from the key, in keys. Higher = a bigger glow, a wider "
                     "sparkle area or a thicker ring."),
        schema::real("reactive_speed", 0.5, 60.0, 0.5, defaults_.speed,
                     "How fast ripple and splash rings spread, in keys per second. Higher = rings race "
                     "across the board; lower = slow, visible waves."),
        schema::real("reactive_decay", 0.05, 10.0, 0.05, defaults_.decay,
                     "Seconds the light lingers before it fades to about a third. Smaller = snappy "
                     "flashes; larger = long trails that build up as you type."),
        schema::real("reactive_intensity", 0.0, 2.0, 0.05, defaults_.intensity,
                     "Brightness of the reaction. 0 turns the light off; above 1 it stands out even on "
                     "bright patterns."),
        schema::flag("reactive_hold", defaults_.hold,
                     "Keep a key lit for as long as it is held down, handy for WASD and modifiers. Off = "
                     "every press just flashes and fades."),
    };
    for (auto& p : add) {
        if (std::find(covered.begin(), covered.end(), p.key) != covered.end()) continue;
        p.group = g;
        schema.params.push_back(std::move(p));
    }
}

}  // namespace kb::cfg
