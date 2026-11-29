#include "keyboard_configurator/premium_presets.hpp"

#include <algorithm>
#include <cmath>

#include "keyboard_configurator/effect_schema.hpp"

namespace kb::cfg {

namespace {

constexpr double kPi = 3.14159265358979323846;

double smoothstep(double a, double b, double x) {
    const double t = std::clamp((x - a) / (b - a), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

std::uint8_t to8(double v) { return static_cast<std::uint8_t>(std::clamp(std::lround(v), 0L, 255L)); }

void readColors(const ParameterMap& params, const char* key, std::vector<RgbColor>& target) {
    if (auto it = params.find(key); it != params.end()) {
        auto parsed = color::palette(it->second);
        if (!parsed.empty()) target = std::move(parsed);
    }
}

void readColor(const ParameterMap& params, const char* key, RgbColor& target) {
    if (auto it = params.find(key); it != params.end()) target = color::hex(it->second, target);
}

std::string joinColors(const std::vector<RgbColor>& colors) {
    std::string out;
    char buf[8];
    for (const auto& c : colors) {
        std::snprintf(buf, sizeof buf, "#%02X%02X%02X", c.r, c.g, c.b);
        if (!out.empty()) out += ',';
        out += buf;
    }
    return out;
}

// Spreads `amount` over the four keys around a point, by closeness.
template <typename Put>
void splat(const GameBoard& grid, double x, double y, double amount, Put&& put) {
    const double fx = std::floor(x), fy = std::floor(y);
    const double ax = x - fx, ay = y - fy;
    const double w[4] = {(1 - ax) * (1 - ay), ax * (1 - ay), (1 - ax) * ay, ax * ay};
    for (int c = 0; c < 4; ++c) {
        if (w[c] < 0.01) continue;
        if (auto key = grid.index(static_cast<int>(fx) + (c & 1), static_cast<int>(fy) + (c >> 1))) {
            put(*key, w[c] * amount);
        }
    }
}

}  // namespace

void BoardSpace::ensure(const KeyboardModel& model) {
    if (keys == model.keyCount()) return;
    const KeyPositions p = physicalKeyPositions(model);
    keys = model.keyCount();
    x.resize(keys);
    y.resize(keys);
    for (std::size_t k = 0; k < keys; ++k) {
        x[k] = p.x[k] * p.keys_across;
        y[k] = p.y[k] * p.keys_across;
    }
    width = p.keys_across + 1.0;
    height = p.height * p.keys_across + 1.0;
}

// ---------------------------------------------------------------- aurora

void AuroraPreset::configure(const ParameterMap& params) {
    fx_.configure(params);
    readColors(params, "colors", colors_);
    readColor(params, "crown", crown_);
    param::number(params, "speed", speed_);
    param::number(params, "width", width_);
    param::number(params, "brightness", brightness_);
    param::integer(params, "curtains", curtains_);
    speed_ = std::clamp(speed_, 0.0, 4.0);
    width_ = std::clamp(width_, 0.5, 8.0);
    brightness_ = std::clamp(brightness_, 0.1, 2.0);
    curtains_ = std::clamp(curtains_, 1, 6);
    ramp_.setStops(colors_);
}

void AuroraPreset::render(const KeyboardModel& model, double t, KeyColorFrame& frame) {
    if (frame.size() != model.keyCount()) frame.resize(model.keyCount());
    board_.ensure(model);
    fx_.update(model);
    const double W = board_.width, H = std::max(1.0, board_.height - 1.0);
    const double s = t * speed_;
    for (std::size_t k = 0; k < board_.keys; ++k) {
        const double X = board_.x[k], yn = board_.y[k] / H;  // 0 top, 1 bottom
        double intensity = 0.0;
        for (int i = 0; i < curtains_; ++i) {
            // Each curtain's centre wanders the width; it hangs and sways,
            // more at the bottom, like fabric.
            const double centre = W * (0.5 + 0.46 * std::sin(s * 0.13 * (1.0 + 0.37 * i) + i * 2.1));
            const double sway = 1.8 * std::sin(yn * 2.4 + s * 0.6 + i * 1.7) * yn;
            const double w = width_ * (0.75 + 0.25 * std::sin(s * 0.21 + i));
            const double d = X - centre - sway;
            const double band = std::exp(-d * d / (2.0 * w * w));
            // Fine vertical rays rippling through the curtain.
            const double rays = 0.62 + 0.38 * std::sin(X * 1.9 + s * 1.3 + i * 3.0) *
                                           std::sin(X * 0.7 - s * 0.4 + i);
            intensity += band * rays;
        }
        // Real aurora is brightest along a low edge and glows faintly above.
        const double profile = std::exp(-(yn - 0.66) * (yn - 0.66) / 0.12) + 0.45 * (1.0 - yn);
        const double v = std::clamp(intensity * profile * brightness_, 0.0, 1.0);
        RgbColor c = ramp_.at(v);
        // The crown: a second hue high in the curtain.
        const double crown = std::clamp((1.0 - yn) * v * 0.85, 0.0, 0.65);
        if (crown > 0.02) c = ColorRamp::mix(c, crown_, crown);
        frame.setColor(k, c);
    }
    fx_.apply(frame, colors_.back());
}

EffectSchema AuroraPreset::describe() const {
    EffectSchema s{"Aurora", "ambient",
                   "Curtains of northern lights drifting across the board, with fine rays and a "
                   "second hue at the top.",
                   {
                       schema::colors("colors", "#020611,#0A3D3A,#19E68C",
                                      "Night sky to curtain: the first colour is the dark sky, "
                                      "the last the brightest part of the lights."),
                       schema::color("crown", "#7A5CFF",
                                     "The hue high in the curtains, where real aurora turns "
                                     "violet or red."),
                       schema::real("speed", 0.0, 4.0, 0.05, 0.35,
                                    "How fast the curtains drift and sway. Low values are the "
                                    "calm, slow look of the real thing."),
                       schema::real("width", 0.5, 8.0, 0.1, 2.2,
                                    "Curtain width in keys. Wide = soft glow; narrow = distinct "
                                    "ribbons."),
                       schema::integer("curtains", 1, 6, 3, "How many curtains move at once."),
                       schema::real("brightness", 0.1, 2.0, 0.05, 1.5,
                                    "Overall glow. Above 1 the curtains saturate into solid "
                                    "bands."),
                   }};
    fx_.extendSchema(s);
    return s;
}

// -------------------------------------------------------------- pacifica

void PacificaPreset::configure(const ParameterMap& params) {
    fx_.configure(params);
    readColors(params, "colors", colors_);
    readColor(params, "whitecap", whitecap_);
    param::number(params, "speed", speed_);
    param::number(params, "whitecaps", caps_);
    speed_ = std::clamp(speed_, 0.0, 4.0);
    caps_ = std::clamp(caps_, 0.0, 1.0);
    ramp_.setStops(colors_);
}

void PacificaPreset::render(const KeyboardModel& model, double t, KeyColorFrame& frame) {
    if (frame.size() != model.keyCount()) frame.resize(model.keyCount());
    board_.ensure(model);
    fx_.update(model);
    // Four swells at different scales, speeds and headings.
    struct Layer { double kx, ky, rate, amount, phase; };
    static const Layer layers[] = {
        {0.62, 0.18, 0.55, 0.42, 0.0},   // two or three swells across the board
        {0.95, -0.40, -0.80, 0.30, 1.7},
        {0.41, 0.60, 0.33, 0.28, 3.1},
        {1.35, 0.10, 1.10, 0.18, 4.4},   // fine chop
    };
    const RgbColor base = colors_.front();
    const double s = t * speed_;
    for (std::size_t k = 0; k < board_.keys; ++k) {
        const double X = board_.x[k], Y = board_.y[k];
        double r = base.r, g = base.g, b = base.b, sum = 0.0;
        for (int i = 0; i < 4; ++i) {
            const Layer& L = layers[i];
            const double p = X * L.kx + Y * L.ky + s * L.rate + L.phase;
            const double wave = 0.5 + 0.5 * std::sin(p + 0.8 * std::sin(p * 0.5 + s * 0.3 * (i + 1)));
            // Squared, so a swell adds light near its crest and the troughs
            // between swells stay deep: contrast, not a flat blue wash.
            const double crest = wave * wave;
            const RgbColor c = ramp_.at(wave);
            r += c.r * L.amount * crest;
            g += c.g * L.amount * crest;
            b += c.b * L.amount * crest;
            sum += crest * L.amount;
        }
        // Whitecaps where the swells pile up.
        const double cap = std::clamp((sum - 0.62) * 4.0, 0.0, 1.0) * caps_;
        r += (whitecap_.r - r) * cap;
        g += (whitecap_.g - g) * cap;
        b += (whitecap_.b - b) * cap;
        frame.setColor(k, {to8(r), to8(g), to8(b)});
    }
    fx_.apply(frame, whitecap_);
}

EffectSchema PacificaPreset::describe() const {
    EffectSchema s{"Pacifica", "ambient",
                   "Layered ocean swells rolling across the board, with whitecaps where they "
                   "meet.",
                   {
                       schema::colors("colors", "#000A14,#00284D,#0A5AA0,#1AA6C8",
                                      "Deep water to wave crest. The first colour is the deep "
                                      "sea between swells."),
                       schema::color("whitecap", "#C8F0FF",
                                     "Foam where swells pile up on each other."),
                       schema::real("speed", 0.0, 4.0, 0.05, 0.6,
                                    "How fast the sea moves. Low = a calm swell; high = choppy."),
                       schema::real("whitecaps", 0.0, 1.0, 0.05, 0.5,
                                    "How much foam. 0 = smooth water only."),
                   }};
    fx_.extendSchema(s);
    return s;
}

// ------------------------------------------------------------- breathing

double BreathingPreset::curve(double phase) {
    // Apple's sleep-light breath: exp(sin) rises and falls like lungs -- a
    // long soft low, a gentle peak -- where a plain sine looks mechanical.
    const double e = std::exp(1.0);
    const double v = (std::exp(std::sin(2.0 * kPi * phase - kPi / 2.0)) - 1.0 / e) / (e - 1.0 / e);
    return std::clamp(v, 0.0, 1.0);
}

void BreathingPreset::configure(const ParameterMap& params) {
    fx_.configure(params);
    readColors(params, "colors", colors_);
    param::number(params, "rate", rate_);
    param::number(params, "floor", floor_);
    param::number(params, "sweep", sweep_);
    rate_ = std::clamp(rate_, 1.0, 40.0);
    floor_ = std::clamp(floor_, 0.0, 0.6);
    sweep_ = std::clamp(sweep_, 0.0, 1.0);
}

void BreathingPreset::render(const KeyboardModel& model, double t, KeyColorFrame& frame) {
    if (frame.size() != model.keyCount()) frame.resize(model.keyCount());
    board_.ensure(model);
    fx_.update(model);
    const double period = 60.0 / rate_;
    const std::size_t n = colors_.size();
    for (std::size_t k = 0; k < board_.keys; ++k) {
        // A small lag across the board: a soft sweep instead of a flat blink.
        const double cycles = t / period - sweep_ * board_.x[k] / board_.width;
        const double whole = std::floor(cycles);
        const double phase = cycles - whole;
        const double b = floor_ + (1.0 - floor_) * curve(phase);
        // With several colours, step to the next one while dim, so the
        // change is never seen at full brightness.
        const auto index = static_cast<std::size_t>(static_cast<long long>(whole) % static_cast<long long>(n) + n) % n;
        RgbColor c = colors_[index];
        if (n > 1 && phase < 0.12) {
            c = ColorRamp::mix(colors_[(index + n - 1) % n], c, phase / 0.12);
        }
        // Dim in perceptual lightness (OKLab), not by scaling RGB, so the
        // colour holds its character all the way down.
        frame.setColor(k, ColorRamp::mix(RgbColor{0, 0, 0}, c, b));
    }
    fx_.apply(frame, colors_.front());
}

EffectSchema BreathingPreset::describe() const {
    EffectSchema s{"Breathing", "ambient",
                   "A slow, natural pulse (Apple's breathing curve), never fully off, sweeping "
                   "gently across the board.",
                   {
                       schema::colors("colors", "#3AA0FF",
                                      "One colour, or several to step through one per breath. "
                                      "The change happens while dim."),
                       schema::real("rate", 1.0, 40.0, 0.5, 9.0,
                                    "Breaths per minute. Around 8-12 is restful; a resting person "
                                    "breathes about 12."),
                       schema::real("floor", 0.0, 0.6, 0.01, 0.2,
                                    "How dim it gets between breaths, as perceived lightness. "
                                    "Below about 0.12 an LED is effectively off, so keep it above "
                                    "that for breathing rather than blinking."),
                       schema::real("sweep", 0.0, 1.0, 0.05, 0.25,
                                    "How far the breath lags from left to right. 0 = the whole "
                                    "board at once."),
                   }};
    fx_.extendSchema(s);
    return s;
}

// ------------------------------------------------------------- metaballs

void MetaballsPreset::configure(const ParameterMap& params) {
    fx_.configure(params);
    readColors(params, "colors", colors_);
    readColor(params, "background", background_);
    param::integer(params, "count", count_);
    param::number(params, "speed", speed_);
    param::number(params, "size", size_);
    count_ = std::clamp(count_, 1, 8);
    speed_ = std::clamp(speed_, 0.0, 4.0);
    size_ = std::clamp(size_, 0.5, 6.0);
}

void MetaballsPreset::render(const KeyboardModel& model, double t, KeyColorFrame& frame) {
    if (frame.size() != model.keyCount()) frame.resize(model.keyCount());
    board_.ensure(model);
    fx_.update(model);
    const double W = board_.width - 1.0, H = std::max(1.0, board_.height - 1.0);
    const double s = t * speed_;
    struct Ball { double x, y, r2; RgbColor c; };
    std::vector<Ball> balls;
    for (int i = 0; i < count_; ++i) {
        const double r = size_ * (0.85 + 0.15 * std::sin(s * 0.9 + i * 1.3));
        balls.push_back({W * (0.5 + 0.44 * std::sin(s * (0.31 + 0.07 * i) + i * 1.3)),
                         H * (0.5 + 0.48 * std::sin(s * (0.47 + 0.05 * i) + i * 2.1)), r * r,
                         colors_[static_cast<std::size_t>(i) % colors_.size()]});
    }
    for (std::size_t k = 0; k < board_.keys; ++k) {
        double field = 0.0, r = 0.0, g = 0.0, b = 0.0;
        for (const Ball& ball : balls) {
            const double dx = board_.x[k] - ball.x, dy = board_.y[k] - ball.y;
            const double f = ball.r2 / (dx * dx + dy * dy + 0.35);
            field += f;
            r += ball.c.r * f;
            g += ball.c.g * f;
            b += ball.c.b * f;
        }
        const RgbColor blob{to8(r / field), to8(g / field), to8(b / field)};
        // A soft edge where the field crosses 1, and a brighter core inside.
        const double inside = smoothstep(0.55, 1.15, field);
        RgbColor c = ColorRamp::mix(background_, blob, inside);
        const double core = smoothstep(1.6, 4.0, field) * 0.45;
        if (core > 0.01) c = ColorRamp::mix(c, RgbColor{255, 255, 255}, core);
        frame.setColor(k, c);
    }
    fx_.apply(frame, colors_.front());
}

EffectSchema MetaballsPreset::describe() const {
    EffectSchema s{"Metaballs", "ambient",
                   "Soft lava-lamp blobs that drift, merge and split, each its own colour.",
                   {
                       schema::colors("colors", "#FF5028,#FFAA1E,#DC2878",
                                      "One colour per blob, repeating if there are more blobs "
                                      "than colours. Where blobs merge their colours blend."),
                       schema::color("background", "#080206", "The colour around the blobs."),
                       schema::integer("count", 1, 8, 4, "How many blobs drift at once. More = busier, with more merging."),
                       schema::real("speed", 0.0, 4.0, 0.05, 0.5, "How fast the blobs drift. Low = a slow lava lamp."),
                       schema::real("size", 0.5, 6.0, 0.1, 2.0, "Blob radius in keys. Large blobs merge into one glowing mass."),
                   }};
    fx_.extendSchema(s);
    return s;
}

// ------------------------------------------------------------------ flow

void FlowPreset::configure(const ParameterMap& params) {
    fx_.configure(params);
    readColors(params, "colors", colors_);
    readColor(params, "background", background_);
    param::integer(params, "count", count_);
    param::number(params, "speed", speed_);
    param::number(params, "trail", trail_);
    count_ = std::clamp(count_, 1, 96);
    speed_ = std::clamp(speed_, 0.1, 20.0);
    trail_ = std::clamp(trail_, 0.05, 5.0);
    particles_.clear();
}

void FlowPreset::spawn(Particle& p, double x, double y, bool anywhere) {
    std::uniform_real_distribution<double> u(0.0, 1.0);
    p.x = anywhere ? u(rng_) * (board_.width - 1.0) : x;
    p.y = anywhere ? u(rng_) * (board_.height - 1.0) : y;
    p.age = 0.0;
    p.life = 2.5 + 3.5 * u(rng_);
    p.color = static_cast<std::size_t>(u(rng_) * colors_.size()) % colors_.size();
}

void FlowPreset::render(const KeyboardModel& model, double t, KeyColorFrame& frame) {
    const std::size_t total = model.keyCount();
    if (frame.size() != total) frame.resize(total);
    board_.ensure(model);
    if (grid_.width() == 0) grid_.build(model);
    const auto presses = fx_.update(model);
    if (trail_r_.size() != total) {
        trail_r_.assign(total, 0.0);
        trail_g_.assign(total, 0.0);
        trail_b_.assign(total, 0.0);
    }
    if (particles_.size() != static_cast<std::size_t>(count_)) {
        particles_.resize(static_cast<std::size_t>(count_));
        for (auto& p : particles_) spawn(p, 0, 0, true);
    }
    const double dt = last_time_ < 0.0 ? 0.0 : std::clamp(t - last_time_, 0.0, 0.25);
    last_time_ = t;

    // A burst of particles from each pressed key.
    for (const auto& press : presses) {
        if (press.key_index >= total) continue;
        for (int i = 0; i < 5; ++i) {
            Particle p{};
            spawn(p, board_.x[press.key_index], board_.y[press.key_index], false);
            p.life = 1.2 + 0.4 * i;
            particles_.push_back(p);
        }
    }

    // Trails fade with time, not frames.
    const double keep = std::exp(-dt / trail_);
    for (std::size_t k = 0; k < total; ++k) {
        trail_r_[k] *= keep;
        trail_g_[k] *= keep;
        trail_b_[k] *= keep;
    }
    for (std::size_t i = 0; i < particles_.size(); ++i) {
        Particle& p = particles_[i];
        // The current: a smooth, slowly turning field of directions.
        const double a = 2.0 * kPi * (0.5 + 0.5 * std::sin(p.x * 0.23 + t * 0.11) *
                                                  std::cos(p.y * 0.41 - t * 0.07 + p.x * 0.05));
        p.x += std::cos(a) * speed_ * dt;
        p.y += std::sin(a) * speed_ * 0.55 * dt;
        p.age += dt;
        const bool gone = p.age > p.life || p.x < -1.0 || p.y < -1.0 || p.x > board_.width ||
                          p.y > board_.height;
        if (gone) {
            if (i >= static_cast<std::size_t>(count_)) {  // a burst particle: done
                particles_.erase(particles_.begin() + static_cast<std::ptrdiff_t>(i));
                --i;
                continue;
            }
            spawn(p, 0, 0, true);
        }
        // Fade in and out over the particle's life so none pops.
        const double life = std::min(1.0, std::min(p.age / 0.4, (p.life - p.age) / 0.6));
        const RgbColor c = colors_[p.color % colors_.size()];
        splat(grid_, p.x, p.y, std::max(0.0, life) * 1.25, [&](std::size_t k, double w) {
            trail_r_[k] = std::max(trail_r_[k], c.r * w);
            trail_g_[k] = std::max(trail_g_[k], c.g * w);
            trail_b_[k] = std::max(trail_b_[k], c.b * w);
        });
    }
    for (std::size_t k = 0; k < total; ++k) {
        frame.setColor(k, {to8(background_.r + trail_r_[k]), to8(background_.g + trail_g_[k]),
                           to8(background_.b + trail_b_[k])});
    }
    fx_.apply(frame, colors_.front());
}

EffectSchema FlowPreset::describe() const {
    EffectSchema s{"Flow", "reactive",
                   "Glowing particles drift along an invisible current, leaving trails; keys "
                   "you press release a burst.",
                   {
                       schema::colors("colors", "#50C8FF,#8C78FF,#DCF0FF",
                                      "Particle colours, picked at random for each one."),
                       schema::color("background", "#02040A", "The colour behind the particles."),
                       schema::integer("count", 1, 96, 24, "How many particles drift at once."),
                       schema::real("speed", 0.1, 20.0, 0.1, 3.0, "Particle speed, keys per second."),
                       schema::real("trail", 0.05, 5.0, 0.05, 0.6,
                                    "How long a trail lingers, in seconds. Long trails turn the "
                                    "particles into ribbons."),
                   }};
    fx_.extendSchema(s);
    return s;
}

// ------------------------------------------------------------------- web

void WebPreset::configure(const ParameterMap& params) {
    fx_.configure(params);
    readColor(params, "color", color_);
    readColor(params, "core", core_);
    readColor(params, "background", background_);
    param::integer(params, "strands_min", min_strands_);
    param::integer(params, "strands_max", max_strands_);
    param::number(params, "travel", travel_);
    param::number(params, "decay", decay_);
    param::number(params, "reach", reach_);
    if (auto it = params.find("rings"); it != params.end()) rings_ = it->second != "false" && it->second != "0";
    min_strands_ = std::clamp(min_strands_, 2, 12);
    max_strands_ = std::clamp(max_strands_, min_strands_, 12);
    travel_ = std::clamp(travel_, 0.05, 2.0);
    decay_ = std::clamp(decay_, 0.05, 5.0);
    reach_ = std::clamp(reach_, 1.5, 16.0);
    webs_.clear();
}

void WebPreset::render(const KeyboardModel& model, double t, KeyColorFrame& frame) {
    const std::size_t total = model.keyCount();
    if (frame.size() != total) frame.resize(total);
    board_.ensure(model);
    if (grid_.width() == 0) grid_.build(model);
    frame.fill(background_);
    const auto presses = fx_.update(model);
    // The keyboard's clock: presses are stamped with it, so webs age with it too.
    const double now = fx_.now();

    std::uniform_real_distribution<double> u(0.0, 1.0);
    for (const auto& press : presses) {
        if (press.key_index >= total) continue;
        // A fresh press on a key whose web is fading starts a new one.
        webs_.erase(std::remove_if(webs_.begin(), webs_.end(),
                                   [&](const Web& w) { return w.key == press.key_index; }),
                    webs_.end());
        Web web{press.key_index, board_.x[press.key_index], board_.y[press.key_index],
                press.time_seconds, -1.0, u(rng_) * 100.0, {}};
        // Strands from all around, evenly spread but jittered, so no two
        // webs come in from the same directions.
        const int n = min_strands_ + static_cast<int>(u(rng_) * (max_strands_ - min_strands_ + 1));
        const double base = u(rng_) * 2.0 * kPi;
        for (int i = 0; i < std::min(n, max_strands_); ++i) {
            const double angle = base + i * 2.0 * kPi / n + (u(rng_) - 0.5) * 0.7;
            web.strands.push_back({angle, reach_ * (0.45 + 0.55 * u(rng_)), (u(rng_) - 0.5) * 1.6});
        }
        std::sort(web.strands.begin(), web.strands.end(),
                  [](const Strand& a, const Strand& b) { return a.angle < b.angle; });
        webs_.push_back(std::move(web));
    }

    // Let go: the web starts to fade.
    const auto& held = fx_.held();
    for (Web& web : webs_) {
        if (web.released < 0.0 && now - web.born > 0.05 &&
            std::find(held.begin(), held.end(), web.key) == held.end()) {
            web.released = now;
        }
    }
    webs_.erase(std::remove_if(webs_.begin(), webs_.end(),
                               [&](const Web& w) { return w.released >= 0.0 && now - w.released > decay_ * 5.0; }),
                webs_.end());
    active_.store(!webs_.empty());
    if (webs_.empty()) return;

    std::vector<double> silk(total, 0.0), glow(total, 0.0);
    auto put_silk = [&](std::size_t k, double w) { silk[k] = std::max(silk[k], w); };

    for (const Web& web : webs_) {
        const double age = now - web.born;
        const double p = 1.0 - std::pow(1.0 - std::clamp(age / travel_, 0.0, 1.0), 3.0);  // ease out
        const double fade = web.released < 0.0 ? 1.0 : std::exp(-(now - web.released) / decay_);
        if (fade < 0.01) continue;

        // A point on a strand: u = 0 at its far end, 1 at the key; bowed a
        // little so strands look spun, not ruled.
        auto point = [&](const Strand& s, double at, double& x, double& y) {
            const double sx = web.kx + std::cos(s.angle) * s.length;
            const double sy = web.ky + std::sin(s.angle) * s.length * 0.8;
            const double nx = -std::sin(s.angle), ny = std::cos(s.angle);
            const double bow = s.curve * std::sin(kPi * at);
            x = sx + (web.kx - sx) * at + nx * bow;
            y = sy + (web.ky - sy) * at + ny * bow;
        };

        for (const Strand& s : web.strands) {
            // The strand shoots in from its far end towards the key.
            for (double at = 0.0; at <= p + 1e-9; at += 0.06) {
                double x = 0, y = 0;
                point(s, at, x, y);
                // Faint far out, bright near the key: the eye reads strands
                // converging on it instead of a grey fog.
                const double near = 0.18 + 0.82 * std::pow(at, 1.6);
                const double head = p < 1.0 ? std::pow(at / std::max(p, 1e-6), 3.0) : 0.0;
                const double shimmer = 0.85 + 0.15 * std::sin(t * 5.0 + at * 9.0 + web.seed + s.angle);
                splat(grid_, x, y, fade * std::max(near * shimmer, head), put_silk);
            }
        }
        // Cross-threads between neighbouring strands once the web has landed
        // and the key is still held.
        if (rings_ && p >= 1.0) {
            const double spun = std::clamp((age - travel_) / 0.3, 0.0, 1.0) * fade;
            for (double ring : {0.4, 0.72}) {
                for (std::size_t i = 0; i < web.strands.size(); ++i) {
                    double ax = 0, ay = 0, bx = 0, by = 0;
                    point(web.strands[i], ring, ax, ay);
                    point(web.strands[(i + 1) % web.strands.size()], ring, bx, by);
                    for (double f = 0.0; f <= 1.0; f += 0.12) {
                        splat(grid_, ax + (bx - ax) * f, ay + (by - ay) * f, (0.12 + 0.3 * ring) * spun, put_silk);
                    }
                }
            }
        }
        // The key itself, where the strands meet.
        const double pulse = web.released < 0.0 ? 0.85 + 0.15 * std::sin(t * 4.0 + web.seed) : 1.0;
        glow[web.key] = std::max(glow[web.key], p * fade * pulse);
    }

    for (std::size_t k = 0; k < total; ++k) {
        RgbColor c = background_;
        if (silk[k] > 0.004) c = blendColors(c, mixColors({0, 0, 0}, color_, std::min(1.0, silk[k])), BlendMode::Screen);
        if (glow[k] > 0.004) c = ColorRamp::mix(c, core_, std::min(1.0, glow[k]));
        frame.setColor(k, c);
    }
}

EffectSchema WebPreset::describe() const {
    EffectSchema s{"Web", "reactive",
                   "Press a key and strands of web shoot in from several directions to meet at "
                   "it; hold it and the web stays and spins cross-threads; let go and it fades. "
                   "Works for several keys at once.",
                   {
                       schema::color("color", "#D2E1FF", "The silk: colour of the strands."),
                       schema::color("core", "#FF783C", "The pressed key, where the strands meet."),
                       schema::color("background", "#000000", "The colour of the board between and behind the webs."),
                       schema::integer("strands_min", 2, 12, 4, "The fewest strands a web has; each press picks a new count."),
                       schema::integer("strands_max", 2, 12, 7,
                                       "Most strands in a web. Each press picks a number in "
                                       "between and new directions."),
                       schema::real("reach", 1.5, 16.0, 0.5, 4.5,
                                    "How far out the strands start, in keys. Each strand varies "
                                    "between about half this and all of it."),
                       schema::real("travel", 0.05, 2.0, 0.05, 0.35,
                                    "Seconds for the strands to reach the key."),
                       schema::real("decay", 0.05, 5.0, 0.05, 0.8,
                                    "How long the web lingers after you let go, in seconds."),
                       schema::flag("rings", true,
                                    "Spin cross-threads between the strands while the key is "
                                    "held, like a real web."),
                   }};
    fx_.extendSchema(s, {"reactive_style"});
    return s;
}

}  // namespace kb::cfg
