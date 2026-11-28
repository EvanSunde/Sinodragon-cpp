#include "keyboard_configurator/smoke_preset.hpp"

#include <algorithm>
#include <cmath>
#include <cctype>
#include <vector>

namespace kb::cfg {

namespace {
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

int fastfloor(double x) { return static_cast<int>(x >= 0 ? x : x - 1); }

double lerp(double a, double b, double t) { return a + (b - a) * t; }

double fade(double t) { return t*t*t*(t*(t*6-15)+10); }

int p[512];
bool p_init = false;
int perm_table[256] = {
    151,160,137,91,90,15,131,13,201,95,96,53,194,233,7,225,
    140,36,103,30,69,142,8,99,37,240,21,10,23,190, 6,148,
    247,120,234,75,0,26,197,62,94,252,219,203,117,35,11,32,
    57,177,33,88,237,149,56,87,174,20,125,136,171,168, 68,175,
    74,165,71,134,139,48,27,166,77,146,158,231,83,111,229,122,
    60,211,133,230,220,105,92,41,55,46,245,40,244,102,143,54,
    65,25,63,161, 1,216,80,73,209,76,132,187,208, 89,18,169,
    200,196,135,130,116,188,159,86,164,100,109,198,173,186, 3,64,
    52,217,226,250,124,123, 5,202,38,147,118,126,255,82,85,212,
    207,206,59,227,47,16,58,17,182,189,28, 42,223,183,170,213,
    119,248,152, 2,44,154,163, 70,221,153,101,155,167, 43,172,
    9,129,22,39,253, 19,98,108,110,79,113,224,232,178,185, 112,
    104,218,246,97,228,251,34,242,193,238,210,144,12,191,179,162,
    241, 81, 51,145,235,249,14,239,107, 49,192,214, 31,181,199,
    106,157,184, 84,204,176,115,121,50,45,127, 4,150,254,138,
    236,205, 93,222,114, 67,29, 24, 72,243,141,128,195,78,66
};

void ensure_perm() {
    if (p_init) return;
    for (int i = 0; i < 256; ++i) p[i] = perm_table[i];
    for (int i = 0; i < 256; ++i) p[256 + i] = p[i];
    p_init = true;
}

inline double grad(int hash, double x, double y, double z) {
    int h = hash & 15;
    double u = h < 8 ? x : y;
    double v = h < 4 ? y : (h == 12 || h == 14 ? x : z);
    return ((h & 1) ? -u : u) + ((h & 2) ? -v : v);
}

double perlin(double x, double y, double z) {
    ensure_perm();
    int X = fastfloor(x) & 255;
    int Y = fastfloor(y) & 255;
    int Z = fastfloor(z) & 255;
    x -= fastfloor(x);
    y -= fastfloor(y);
    z -= fastfloor(z);
    double u = fade(x);
    double v = fade(y);
    double w = fade(z);
    int A = p[X] + Y, AA = p[A] + Z, AB = p[A + 1] + Z;
    int B = p[X + 1] + Y, BA = p[B] + Z, BB = p[B + 1] + Z;
    double res = lerp(
        lerp(
            lerp(grad(p[AA], x, y, z), grad(p[BA], x - 1, y, z), u),
            lerp(grad(p[AB], x, y - 1, z), grad(p[BB], x - 1, y - 1, z), u), v),
        lerp(
            lerp(grad(p[AA + 1], x, y, z - 1), grad(p[BA + 1], x - 1, y, z - 1), u),
            lerp(grad(p[AB + 1], x, y - 1, z - 1), grad(p[BB + 1], x - 1, y - 1, z - 1), u), v), w);
    return (res + 1.0) * 0.5;
}
}

std::string SmokePreset::id() const { return "smoke"; }

void SmokePreset::configure(const ParameterMap& params) {
    fx_.configure(params);
    if (auto it = params.find("speed"); it != params.end()) speed_ = std::stod(it->second);
    if (auto it = params.find("scale"); it != params.end()) scale_ = std::stod(it->second);
    if (auto it = params.find("octaves"); it != params.end()) octaves_ = std::max(1, std::stoi(it->second));
    if (auto it = params.find("persistence"); it != params.end()) persistence_ = std::stod(it->second);
    if (auto it = params.find("lacunarity"); it != params.end()) lacunarity_ = std::stod(it->second);
    if (auto it = params.find("drift_x"); it != params.end()) drift_x_ = std::stod(it->second);
    if (auto it = params.find("drift_y"); it != params.end()) drift_y_ = std::stod(it->second);
    if (auto it = params.find("contrast"); it != params.end()) contrast_ = std::max(0.0, std::stod(it->second));
    if (auto it = params.find("color_low"); it != params.end()) color_low_ = parseHexColor(it->second);
    if (auto it = params.find("color_high"); it != params.end()) color_high_ = parseHexColor(it->second);

    auto parseBool = [](std::string v) {
        std::transform(v.begin(), v.end(), v.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        return v == "1" || v == "true" || v == "yes" || v == "on";
    };
    // Same rule as the shared reaction: on unless `reactive = false`.
    reactive_enabled_ = fx_.enabled();
    auto parseClamp = [&](const char* key, double& target, double min_v) {
        if (auto it = params.find(key); it != params.end()) {
            try {
                double val = std::stod(it->second);
                target = std::max(min_v, val);
            } catch (...) {
            }
        }
    };
    parseClamp("reactive_history", reactive_history_, 0.05);
    parseClamp("reactive_decay", reactive_decay_, 0.01);
    parseClamp("reactive_spread", reactive_spread_, 0.005);
    parseClamp("reactive_intensity", reactive_intensity_, 0.0);
    parseClamp("reactive_displacement", reactive_displacement_, 0.0);
    parseClamp("reactive_push_duration", reactive_push_duration_, 0.0);
    if (auto it = params.find("reactive_push"); it != params.end()) {
        reactive_push_ = parseBool(it->second);
    }
}

EffectSchema SmokePreset::describe() const {
    EffectSchema described{
        "Smoke",
        "ambient",
        "Wisps of smoke or cloud that billow, twist and drift across the board, optionally "
        "swirling away from the keys you press.",
        {
            schema::real("speed", 0.0, 2.0, 0.01, 0.2,
                         "How fast the smoke churns and changes shape. Higher = restless, "
                         "boiling smoke; lower = lazy curls; 0 = still (drift still moves it)."),
            schema::real("scale", 0.2, 8.0, 0.1, 2.0,
                         "Size of the wisps. Higher = many small, tight wisps; lower = large, "
                         "soft clouds."),
            schema::real("drift_x", -2.0, 2.0, 0.05, 0.0,
                         "Sideways wind that carries the whole pattern along. Positive drifts "
                         "it left, negative right; further from 0 = stronger wind."),
            schema::real("drift_y", -2.0, 2.0, 0.05, 0.0,
                         "Vertical wind that carries the whole pattern along. Positive makes the "
                         "smoke rise, negative makes it sink."),
            schema::real("contrast", 0.0, 4.0, 0.05, 1.0,
                         "Higher = crisp, sharply separated wisps with more dark gaps; lower = "
                         "a flat, even haze."),
            schema::color("color_low", "#000000",
                          "The colour of clear air between the wisps."),
            schema::color("color_high", "#FFB450",
                          "The colour of the thickest smoke."),
            schema::integer("octaves", 1, 8, 4,
                            "Layers of finer detail stacked on the main shapes. Higher = ragged, "
                            "detailed edges; 1 = smooth blobs. Each layer costs a little CPU."),
            schema::real("persistence", 0.0, 1.0, 0.05, 0.5,
                         "How strong the fine detail is compared with the big shapes. Higher = "
                         "grainy, crackly smoke; lower = soft and smooth."),

            schema::flag("reactive", false,
                         "Makes keypresses push the smoke around the pressed key. The other "
                         "reactive settings do nothing while this is off.")
                .in("Reactive"),
            schema::real("reactive_displacement", 0.0, 2.0, 0.01, 0.35,
                         "How far a keypress moves the smoke. Higher = a big swirl around the "
                         "key; 0 = no reaction.")
                .in("Reactive"),
            schema::real("reactive_intensity", 0.0, 3.0, 0.05, 1.0,
                         "Overall strength of each keypress. Multiplies the displacement, so "
                         "higher = stronger gusts.")
                .in("Reactive"),
            schema::real("reactive_spread", 0.005, 0.5, 0.005, 0.18,
                         "How wide each gust reaches, as a fraction of the board. Higher = many "
                         "keys move; lower = only the pressed key's neighbours.")
                .in("Reactive"),
            schema::real("reactive_decay", 0.01, 3.0, 0.01, 0.45,
                         "Seconds for a gust to settle. Higher = the smoke stays disturbed for "
                         "longer; lower = quick puffs.")
                .in("Reactive"),
            schema::real("reactive_history", 0.05, 5.0, 0.05, 1.2,
                         "How many seconds of recent keypresses still count. Longer lets fast "
                         "typing pile up into a bigger disturbance.")
                .in("Reactive"),
            schema::real("reactive_push_duration", 0.0, 2.0, 0.05, 0.2,
                         "Seconds after which a keypress stops moving the smoke at all, fading "
                         "out evenly over that time. 0 = no cut-off, only the decay applies.")
                .in("Reactive"),
            schema::flag("reactive_push", false,
                         "Flips the direction of the gust. Off = the smoke puffs outward from the "
                         "key; on = it is sucked in towards the key.")
                .in("Reactive"),

            schema::real("lacunarity", 1.0, 4.0, 0.1, 2.0,
                         "How much finer each detail layer is than the one before. Higher = "
                         "detail that is busier and grittier; near 1 = layers blur together.")
                .in("Advanced"),
        },
    };
    fx_.extendSchema(described);
    return described;
}

void SmokePreset::buildCoords(const KeyboardModel& model) {
    const auto& layout = model.layout();
    std::size_t total = model.keyCount();
    xs_.assign(total, 0.0);
    ys_.assign(total, 0.0);
    std::size_t idx = 0;
    double rows = static_cast<double>(layout.size());
    double max_cols = 1.0;
    for (const auto& row : layout) max_cols = std::max<double>(max_cols, row.size());
    for (std::size_t r = 0; r < layout.size(); ++r) {
        const auto& row = layout[r];
        for (std::size_t c = 0; c < row.size(); ++c) {
            xs_[idx] = max_cols > 1.0 ? static_cast<double>(c) / (max_cols - 1.0) : 0.0;
            ys_[idx] = rows > 1.0 ? static_cast<double>(r) / (rows - 1.0) : 0.0;
            ++idx;
        }
    }
    coords_built_ = true;
}

void SmokePreset::render(const KeyboardModel& model,
                         double time_seconds,
                         KeyColorFrame& frame) {
    fx_.update(model);

    const auto total = model.keyCount();
    if (frame.size() != total) frame.resize(total);
    if (!coords_built_) buildCoords(model);

    // Reactive Displacement (Same as before)
    std::vector<double> disp_x;
    std::vector<double> disp_y;
    computeReactiveDisplacement(disp_x, disp_y);

    double t_anim = time_seconds * speed_;
    
    // Wind drift (Base movement)
    double drift_x = time_seconds * drift_x_;
    double drift_y = time_seconds * drift_y_;

    for (std::size_t i = 0; i < total; ++i) {
        double base_x = xs_[i];
        double base_y = ys_[i];

        // Apply Reactive Push
        if (i < disp_x.size()) base_x = std::clamp(base_x + disp_x[i], 0.0, 1.0);
        if (i < disp_y.size()) base_y = std::clamp(base_y + disp_y[i], 0.0, 1.0);

        // --- UPGRADE 1: DOMAIN WARPING (The "Curl") ---
        // We sample noise at a very large scale to "warp" the coordinate grid.
        // This makes the smoke look like it is twisting in the wind, not just scrolling.
        double warp_scale = 1.5; 
        double warp = perlin(base_x * warp_scale, base_y * warp_scale, t_anim * 0.2);
        
        // Distort the coordinates slightly based on the warp noise
        double x = base_x * scale_ + drift_x + (warp * 0.5); 
        double y = base_y * scale_ + drift_y + (warp * 0.5);

        // --- UPGRADE 2: TURBULENCE (The "Billow") ---
        double amp = 1.0;
        double freq = 1.0;
        double sum = 0.0;
        double norm = 0.0;

        for (int o = 0; o < octaves_; ++o) {
            // Get noise [0, 1]
            double n = perlin(x * freq, y * freq, t_anim * freq);
            
            // Convert to [-1, 1] range to get the "crease"
            double raw = 2.0 * n - 1.0;
            
            // Absolute value creates sharp ridges (fire/smoke look)
            sum += amp * std::abs(raw);
            
            norm += amp;
            amp *= persistence_;
            freq *= lacunarity_;
        }

        double v = norm > 0.0 ? sum / norm : 0.0;

        // Invert so 0 is "wispy edge" and 1 is "thick center" (optional, depends on taste)
        v = 1.0 - v; 

        // Apply Contrast
        v = (v - 0.5) * contrast_ + 0.5;
        
        // --- UPGRADE 3: DENSITY CURVE (The "Wisp") ---
        // Smoke is not linear. Pushing 'v' to a power (e.g., cubed) makes the 
        // thin parts transparent and the thick parts solid.
        // Higher power = thinner, sharper wisps.
        v = std::pow(std::clamp(v, 0.0, 1.0), 3.0); 

        // Color Blending
        RgbColor c{};
        // 'color_low_' is usually background (black/transparent)
        // 'color_high_' is the smoke color (gray/white)
        c.r = static_cast<std::uint8_t>(std::clamp<int>(std::lround(lerp(color_low_.r, color_high_.r, v)), 0, 255));
        c.g = static_cast<std::uint8_t>(std::clamp<int>(std::lround(lerp(color_low_.g, color_high_.g, v)), 0, 255));
        c.b = static_cast<std::uint8_t>(std::clamp<int>(std::lround(lerp(color_low_.b, color_high_.b, v)), 0, 255));
        frame.setColor(i, c);
    }

    fx_.apply(frame, color_high_);
}

void SmokePreset::computeReactiveDisplacement(std::vector<double>& dx, std::vector<double>& dy) {
    const std::size_t total = xs_.size();
    if (!reactive_enabled_ || !provider_ || !coords_built_ || total == 0) {
        return;
    }

    // Reset vectors
    dx.assign(total, 0.0);
    dy.assign(total, 0.0);

    const auto events = provider_->recentEvents(reactive_history_);
    if (events.empty()) {
        return;
    }

    // Constants
    const double base_disp = std::max(0.0, reactive_displacement_);
    
    // OPTIMIZATION 1: Early Exit
    // If displacement strength is zero, there is nothing to calculate.
    if (base_disp <= 0.0) return; 

    const double spread = std::max(0.01, reactive_spread_);
    const double sigma2 = 2.0 * spread * spread;
    const double decay = std::max(0.01, reactive_decay_);
    const double now = provider_->nowSeconds();
    const double direction_sign = reactive_push_ ? 1.0 : -1.0;
    const double push_window = std::max(0.0, reactive_push_duration_);

    // OPTIMIZATION 2: Distance Cutoff
    // Any smoke particle further than this is invisible (< 0.5% opacity)
    // -ln(0.005) is approx 5.3. Using 6.0 covers the visible range safely.
    const double cutoff_dist2 = 6.0 * sigma2; 

    for (const auto& ev : events) {
        if (ev.key_index >= total) continue;

        const double age = std::max(0.0, now - ev.time_seconds);
        if (push_window > 0.0 && age > push_window) continue;

        double window_factor = 1.0;
        if (push_window > 0.0) {
            window_factor = std::max(0.0, 1.0 - age / push_window);
        }

        const double temporal = std::exp(-age / decay) * window_factor;
        const double weight = ev.intensity * reactive_intensity_ * temporal;

        // OPTIMIZATION 3: Weight Cutoff
        // If the event is too old/weak (less than 0.5% effect), skip it.
        if (weight <= 0.005) continue;

        const double ex = xs_[ev.key_index];
        const double ey = ys_[ev.key_index];

        // INNER LOOP
        for (std::size_t k = 0; k < total; ++k) {
            const double px = xs_[k] - ex;
            const double py = ys_[k] - ey;
            const double dist2 = px * px + py * py;

            // OPTIMIZATION 4: Spatial Skip
            // Skip exp() and sqrt() if the key is too far away
            if (dist2 > cutoff_dist2) continue;

            const double spatial = std::exp(-dist2 / sigma2);
            const double magnitude = base_disp * weight * spatial;

            // Ensure we don't divide by zero
            if (dist2 > 1e-6) {
                const double len = std::sqrt(dist2);
                // Normalized direction vector * magnitude
                dx[k] += direction_sign * (px / len) * magnitude;
                dy[k] += direction_sign * (py / len) * magnitude;
            }
        }
    }
}  

void SmokePreset::setKeyActivityProvider(KeyActivityProviderPtr provider) {
    provider_ = provider;
    fx_.attach(std::move(provider));
}

}// namespace kb::cfg
