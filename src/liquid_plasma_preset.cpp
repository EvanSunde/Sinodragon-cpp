#include "keyboard_configurator/liquid_plasma_preset.hpp"

#include "keyboard_configurator/game_preset.hpp"

#include <algorithm>
#include <cmath>
#include <cctype>
#include <string>

namespace kb::cfg {

namespace {
RgbColor hsvToRgb(double h, double s, double v) {
    double c = v * s;
    double x = c * (1 - std::fabs(std::fmod(h / 60.0, 2) - 1));
    double m = v - c;
    double r = 0, g = 0, b = 0;
    if (h < 60) { r = c; g = x; }
    else if (h < 120) { r = x; g = c; }
    else if (h < 180) { g = c; b = x; }
    else if (h < 240) { g = x; b = c; }
    else if (h < 300) { r = x; b = c; }
    else { r = c; b = x; }
    return {
        static_cast<std::uint8_t>(std::lround(std::clamp((r + m) * 255.0, 0.0, 255.0))),
        static_cast<std::uint8_t>(std::lround(std::clamp((g + m) * 255.0, 0.0, 255.0))),
        static_cast<std::uint8_t>(std::lround(std::clamp((b + m) * 255.0, 0.0, 255.0)))
    };
}

std::uint8_t mix8(std::uint8_t a, std::uint8_t b, double t) {
    t = std::clamp(t, 0.0, 1.0);
    return static_cast<std::uint8_t>(std::clamp<int>(static_cast<int>(std::lround(a + (b - a) * t)), 0, 255));
}

RgbColor parseHexColor(const std::string& value) {
    if (value.size() != 7 || value.front() != '#') {
        return {255, 255, 255};
    }
    auto hexToComponent = [](char hi, char lo) -> std::uint8_t {
        auto hexValue = [](char ch) -> int {
            if (ch >= '0' && ch <= '9') return ch - '0';
            char upper = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
            if (upper >= 'A' && upper <= 'F') return 10 + (upper - 'A');
            return 0;
        };
        return static_cast<std::uint8_t>((hexValue(hi) << 4) | hexValue(lo));
    };
    return {
        hexToComponent(value[1], value[2]),
        hexToComponent(value[3], value[4]),
        hexToComponent(value[5], value[6])
    };
}
}

std::string LiquidPlasmaPreset::id() const { return "liquid_plasma"; }

void LiquidPlasmaPreset::configure(const ParameterMap& params) {
    fx_.configure(params);
    if (auto it = params.find("speed"); it != params.end()) speed_ = std::stod(it->second);
    if (auto it = params.find("scale"); it != params.end()) scale_ = std::stod(it->second);
    if (auto it = params.find("saturation"); it != params.end()) saturation_ = std::stod(it->second);
    if (auto it = params.find("value"); it != params.end()) value_ = std::stod(it->second);
    if (auto it = params.find("wave_complexity"); it != params.end()) {
        try { wave_complexity_ = std::stoi(it->second); } catch (...) {}
        if (wave_complexity_ < 1) wave_complexity_ = 1;
        if (wave_complexity_ > 10) wave_complexity_ = 10;
    }
    if (auto it = params.find("mix_mode"); it != params.end()) {
        std::string m = it->second; std::transform(m.begin(), m.end(), m.begin(), [](unsigned char c){ return static_cast<char>(std::tolower(c)); });
        if (m == "nearest") mix_mode_ = MixMode::Nearest; else mix_mode_ = MixMode::Linear;
    }
    if (auto it = params.find("colors"); it != params.end()) {
        palette_.clear();
        const std::string& s = it->second;
        std::string token;
        for (std::size_t i = 0; i <= s.size(); ++i) {
            if (i == s.size() || s[i] == ',') {
                // trim spaces
                std::size_t a = 0, b = token.size();
                while (a < b && std::isspace(static_cast<unsigned char>(token[a]))) ++a;
                while (b > a && std::isspace(static_cast<unsigned char>(token[b-1]))) --b;
                if (b > a) {
                    std::string hex = token.substr(a, b - a);
                    if (hex.size() == 7 && hex[0] == '#') {
                        palette_.push_back(parseHexColor(hex));
                        if (palette_.size() >= 10) break;
                    }
                }
                token.clear();
            } else {
                token.push_back(s[i]);
            }
        }
    }
    auto parseBool = [](std::string value) {
        std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        return value == "1" || value == "true" || value == "yes" || value == "on";
    };
    // Same rule as the shared reaction: on unless `reactive = false`.
    reactive_enabled_ = fx_.enabled();
    auto parseClamp = [&](const char* key, double& target, double min_v) {
        if (auto it = params.find(key); it != params.end()) {
            try {
                double v = std::stod(it->second);
                target = std::max(min_v, v);
            } catch (...) {
            }
        }
    };
    if (auto it = params.find("reactive_ripple"); it != params.end()) {
        reactive_ripple_enabled_ = parseBool(it->second);
    }

    parseClamp("reactive_history", reactive_history_, 0.05);
    parseClamp("reactive_decay", reactive_decay_, 0.01);
    parseClamp("reactive_spread", reactive_spread_, 0.005);
    parseClamp("reactive_intensity", reactive_intensity_, 0.0);
    parseClamp("reactive_displacement", reactive_displacement_, 0.0);
    parseClamp("reactive_phase_shift", reactive_phase_shift_, 0.0);
    parseClamp("reactive_turbulence", reactive_turbulence_, 0.0);
    parseClamp("reactive_push_duration", reactive_push_duration_, 0.0);
    if (auto it = params.find("reactive_push"); it != params.end()) {
        reactive_push_ = parseBool(it->second);
    }
    if (auto it = params.find("reactive_splash"); it != params.end()) {
        reactive_splash_enabled_ = parseBool(it->second);
    }

    if (auto it = params.find("contrast"); it != params.end()) {
        try {
            contrast_ = std::clamp(std::stod(it->second), 0.1, 4.0);
        } catch (...) {
        }
    }
    ramp_.setStops(palette_);
}

EffectSchema LiquidPlasmaPreset::describe() const {
    EffectSchema described{
        "Liquid plasma",
        "ambient",
        "Smooth, flowing blobs of colour that swirl across the board like a lava lamp, "
        "optionally rippling around the keys you press.",
        {
            schema::real("speed", 0.0, 3.0, 0.05, 0.6,
                         "How fast the liquid flows. Higher = lively churning; lower = slow, "
                         "drifting swells; 0 freezes it."),
            schema::real("scale", 0.1, 10.0, 0.1, 2.5,
                         "Size of the blobs. Higher = smaller, busier blobs; lower = big, slow "
                         "swells of colour."),
            schema::real("contrast", 0.1, 4.0, 0.05, 1.0,
                         "How strongly the pattern reaches the darkest and brightest ends of the "
                         "palette. Higher = bold, punchy colour; lower = softer and more muted."),
            schema::integer("wave_complexity", 1, 10, 4,
                            "How many overlapping waves make up the pattern. Higher = more "
                            "intricate, turbulent shapes; lower = simple, regular bands."),
            schema::colors("colors", "",
                           "The colours the liquid flows through, in order (up to 10). Leave "
                           "unset for a full rainbow instead.")
                .opt(),
            schema::choice("mix_mode", {"linear", "nearest"}, "linear",
                           "How neighbouring palette colours meet. Linear blends them smoothly; "
                           "nearest gives hard-edged bands of solid colour."),
            schema::real("saturation", 0.0, 1.0, 0.01, 0.9,
                         "Only for the rainbow (no colours set): how vivid it is. Lower = paler "
                         "pastels."),
            schema::real("value", 0.0, 1.0, 0.01, 1.0,
                         "Only for the rainbow (no colours set): its brightness. Lower = dimmer."),

            schema::flag("reactive", false,
                         "Makes keypresses disturb the liquid around the pressed key. The other "
                         "reactive settings do nothing while this is off.")
                .in("Reactive"),
            schema::real("reactive_intensity", 0.0, 3.0, 0.05, 1.0,
                         "Overall strength of the disturbance from each keypress. Higher = "
                         "bigger, more obvious splashes; 0 = none.")
                .in("Reactive"),
            schema::real("reactive_displacement", 0.0, 2.0, 0.01, 0.18,
                         "How far a keypress bends the pattern around the key. Higher = the "
                         "liquid visibly bulges or warps; 0 = no bending.")
                .in("Reactive"),
            schema::real("reactive_phase_shift", 0.0, 5.0, 0.05, 1.0,
                         "How far a keypress pushes the nearby colours through the palette, "
                         "making them flash to different shades. 0 = presses only bend the "
                         "pattern.")
                .in("Reactive"),
            schema::real("reactive_spread", 0.005, 0.5, 0.005, 0.12,
                         "How wide each splash reaches, as a fraction of the board. Higher = "
                         "broad waves that move many keys; lower = a tight spot on the key.")
                .in("Reactive"),
            schema::real("reactive_decay", 0.01, 3.0, 0.01, 0.35,
                         "Seconds for a splash to die away. Higher = lingering disturbances; "
                         "lower = quick flicks.")
                .in("Reactive"),
            schema::real("reactive_history", 0.05, 5.0, 0.05, 1.2,
                         "How many seconds of recent keypresses still count. Longer lets fast "
                         "typing build up into a bigger disturbance.")
                .in("Reactive"),
            schema::real("reactive_push_duration", 0.0, 2.0, 0.05, 0.2,
                         "Seconds after which a keypress stops having any effect at all, "
                         "fading out evenly over that time. 0 = no cut-off, only the decay "
                         "applies.")
                .in("Reactive"),
            schema::flag("reactive_push", false,
                         "Flips the direction of the disturbance. Off = the pattern swells "
                         "outward from the key like a bubble; on = it is drawn in towards the "
                         "key.")
                .in("Reactive"),
            schema::flag("reactive_ripple", false,
                         "Turns each splash into rings that spread out from the key, like a "
                         "pebble dropped in water.")
                .in("Reactive"),
            schema::flag("reactive_splash", false,
                         "Lets each splash drift away with the flow instead of staying on the "
                         "key; faster liquid carries it further.")
                .in("Reactive"),
            schema::real("reactive_turbulence", 0.0, 2.0, 0.05, 0.0,
                         "Roughens the shape of each splash so it is less perfectly round. A "
                         "subtle effect; 0 = smooth.")
                .in("Reactive"),
        },
    };
    fx_.extendSchema(described);
    return described;
}

void LiquidPlasmaPreset::buildCoords(const KeyboardModel& model) {
    const KeyPositions positions = physicalKeyPositions(model);
    xs_ = positions.x;
    ys_ = positions.y;
    coords_built_ = true;
}

void LiquidPlasmaPreset::render(const KeyboardModel& model,
                                double time_seconds,
                                KeyColorFrame& frame) {
    fx_.update(model);

    const auto total = model.keyCount();
    if (frame.size() != total) frame.resize(total);
    if (!coords_built_) buildCoords(model);

    const double t = time_seconds * speed_ * 2.0 * 3.14159265358979323846;
    std::vector<double> disp_x;
    std::vector<double> disp_y;
    std::vector<double> phase_shift;
    const bool has_reactive_fields = computeReactiveFields(disp_x, disp_y, phase_shift);

    for (std::size_t i = 0; i < total; ++i) {
        double base_x = xs_[i];
        double base_y = ys_[i];
        if (has_reactive_fields && i < disp_x.size()) {
            base_x = std::clamp(base_x + disp_x[i], 0.0, 1.0);
        }
        if (has_reactive_fields && i < disp_y.size()) {
            base_y = std::clamp(base_y + disp_y[i], 0.0, 1.0);
        }
        double x = base_x * scale_;
        double y = base_y * scale_;
        double v = 0.0;
        int terms = 0;
        double local_t = t;
        if (has_reactive_fields && i < phase_shift.size()) {
            local_t += phase_shift[i];
        }
        // Directional sine components based on wave_complexity_
        for (int k = 0; k < wave_complexity_; ++k) {
            double ax = static_cast<double>(2 + k);
            double ay = static_cast<double>(3 + (k % 3));
            v += std::sin(ax * x + local_t * (1.0 + 0.31 * k)); ++terms;
            v += std::sin(ay * y + local_t * (0.73 + 0.17 * k)); ++terms;
            if ((k % 2) == 0) { v += std::sin((ax + ay) * (x + y) + local_t * (0.53 + 0.11 * k)); ++terms; }
        }
        // One radial term
        double r2 = x * x + y * y;
        v += std::sin((2.5 + 0.5 * wave_complexity_) * std::sqrt(r2 + 1e-6) + local_t * (1.0 + 0.21 * wave_complexity_));
        ++terms;
        // A sum of n independent sines is roughly normal with standard
        // deviation sqrt(n/2), so dividing by that gives a unit-variance
        // field however many terms wave_complexity adds. The old mapping
        // divided by the worst case (n) instead, which squeezed nearly all
        // values into the middle third: the ends of the palette -- often its
        // darkest and brightest colours -- almost never appeared. tanh then
        // spreads the field over the whole palette with soft, unclipped ends.
        const double z = v / std::sqrt(0.5 * static_cast<double>(terms));
        const double v01 = 0.5 + 0.5 * std::tanh(0.8 * contrast_ * z);

        RgbColor c{};
        if (!palette_.empty()) {
            if (palette_.size() == 1 || mix_mode_ == MixMode::Nearest) {
                std::size_t idx = static_cast<std::size_t>(std::lround(v01 * (palette_.size() - 1)));
                if (idx >= palette_.size()) idx = palette_.size() - 1;
                c = palette_[idx];
            } else {
                c = ramp_.at(v01);
            }
        } else {
            double hue = 360.0 * v01;
            c = hsvToRgb(hue, std::clamp(saturation_, 0.0, 1.0), std::clamp(value_, 0.0, 1.0));
        }
        frame.setColor(i, c);
    }

    fx_.apply(frame, ReactiveFx::brightest(palette_, RgbColor{255, 255, 255}));
}

bool LiquidPlasmaPreset::computeReactiveFields(std::vector<double>& disp_x,
                                               std::vector<double>& disp_y,
                                               std::vector<double>& phase_shift) {
    if (!reactive_enabled_ || !provider_ || !coords_built_) return false;

    const auto total = xs_.size();
    if (total == 0) return false;

    // Reset outputs
    disp_x.assign(total, 0.0);
    disp_y.assign(total, 0.0);
    phase_shift.assign(total, 0.0);

    const auto events = provider_->recentEvents(reactive_history_);
    if (events.empty()) return false;

    // --- Constants ---
    const double spread = std::max(0.005, reactive_spread_);
    const double sigma2 = 2.0 * spread * spread;
    const double decay = std::max(0.01, reactive_decay_);
    const double now = provider_->nowSeconds();
    
    // OPTIMIZATION: Cutoff distance. 
    // We assume any contribution < 0.5% is invisible.
    // This dramatically reduces CPU load.
    const double cutoff_dist2 = 6.0 * sigma2; 

    const double base_disp = std::max(0.0, reactive_displacement_);
    const double phase_scale = std::max(0.0, reactive_phase_shift_);
    const double direction_sign = reactive_push_ ? 1.0 : -1.0;
    const double push_window = std::max(0.0, reactive_push_duration_);
    const bool calc_displacement = base_disp > 0.0;
    const bool calc_phase = phase_scale > 0.0;

    // Early exit if no visual output is requested
    if (!calc_displacement && !calc_phase) return false;

    for (const auto& ev : events) {
        if (ev.key_index >= total) continue;

        // Temporal Decay
        const double age = std::max(0.0, now - ev.time_seconds);
        if (push_window > 0.0 && age > push_window) continue;

        double window_factor = 1.0;
        if (push_window > 0.0) {
            window_factor = std::max(0.0, 1.0 - age / push_window);
        }

        // Calculate base weight
        const double temporal = std::exp(-age / decay) * window_factor;
        double weight = ev.intensity * reactive_intensity_ * temporal;
        
        // Skip invisible events
        if (weight <= 0.005) continue; 

        // UPGRADE 3: Splash Velocity (Drift)
        // Moves the epicenter of the ripple based on the liquid speed
        double drift_x = 0.0;
        double drift_y = 0.0;
        if (reactive_splash_enabled_) {
             // Drifting roughly 50% of the main liquid speed
             // You can make this direction dynamic if your preset has a direction vector
             drift_x = age * speed_ * 0.5;
             drift_y = age * speed_ * 0.5;
        }

        const double ex = xs_[ev.key_index] + drift_x;
        const double ey = ys_[ev.key_index] + drift_y;

        // INNER LOOP: Iterate keys
        for (std::size_t k = 0; k < total; ++k) {
            
            // UPGRADE 2: Turbulence (Warp)
            // Adds pseudo-random offsets to key positions.
            // Uses a simple sine hash based on key index 'k'.
            double warp = 0.0;
            if (reactive_turbulence_ > 0.0) {
                // Determine 'randomness' from key index
                warp = std::sin(static_cast<double>(k) * 132.5) * 0.02 * reactive_turbulence_;
            }

            const double dx = (xs_[k] + warp) - ex;
            const double dy = (ys_[k] + warp) - ey;
            const double dist2 = dx * dx + dy * dy;

            // OPTIMIZATION: Distance Cutoff
            if (dist2 > cutoff_dist2) continue;

            // Base shape (Gaussian bell curve)
            double spatial = std::exp(-dist2 / sigma2);

            // UPGRADE 1: Ripple (Sine Wave Decay)
            if (reactive_ripple_enabled_) {
                // Calculate distance for the wave function
                // We need sqrt here, but since we are inside the cutoff, it's safe.
                double len = std::sqrt(dist2);
                
                // Formula: sin(distance - time)
                // 20.0 = Wave Density (how many rings)
                // 15.0 = Wave Speed (how fast they expand)
                double wave = std::sin(len * 20.0 - age * 15.0);
                
                // Map [-1, 1] sine wave to [0, 1] range for nicer lighting
                wave = (wave * 0.5) + 0.5;
                
                spatial *= wave;
            }

            const double contribution = weight * spatial;

            // Apply Displacement
            if (calc_displacement) {
                // Ensure we don't divide by zero
                if (dist2 > 1e-6) { 
                    // If we haven't calc'd sqrt yet (ripple disabled), do it now
                    double len = (reactive_ripple_enabled_) ? std::sqrt(dist2) : std::sqrt(dist2);
                    
                    const double magnitude = base_disp * contribution;
                    disp_x[k] += direction_sign * (dx / len) * magnitude;
                    disp_y[k] += direction_sign * (dy / len) * magnitude;
                }
            }

            // Apply Phase Shift
            if (calc_phase) {
                phase_shift[k] += direction_sign * phase_scale * contribution;
            }
        }
    }

    return true;
}
void LiquidPlasmaPreset::setKeyActivityProvider(KeyActivityProviderPtr provider) {
    provider_ = provider;
    fx_.attach(std::move(provider));
}

}  // namespace kb::cfg
