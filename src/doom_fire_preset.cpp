#include "keyboard_configurator/doom_fire_preset.hpp"

#include "keyboard_configurator/game_preset.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace kb::cfg {
namespace {
std::vector<std::string> splitCommaList(const std::string& value) {
    std::vector<std::string> out;
    std::string token;
    for (char ch : value) {
        if (ch == ',') {
            if (!token.empty()) {
                out.push_back(token);
                token.clear();
            }
        } else {
            token.push_back(ch);
        }
    }
    if (!token.empty()) {
        out.push_back(token);
    }
    return out;
}
}

DoomFirePreset::DoomFirePreset()
    : rng_(std::random_device{}()),
      dist_(0.0, 1.0) {
    ensurePalette();
}

std::string DoomFirePreset::id() const { return "doom_fire"; }

void DoomFirePreset::configure(const ParameterMap& params) {
    fx_.configure(params);
    auto parseDouble = [&](const char* key, double& target, double min_value = 0.0) {
        if (auto it = params.find(key); it != params.end()) {
            try {
                double v = std::stod(it->second);
                if (min_value > 0.0) {
                    v = std::max(min_value, v);
                }
                target = v;
            } catch (...) {
            }
        }
    };

    parseDouble("speed", speed_, 0.01);
    parseDouble("cooling", cooling_, 0.0);
    parseDouble("spark_chance", spark_chance_, 0.0);
    parseDouble("spark_intensity", spark_intensity_, 0.0);
    parseDouble("step_interval", step_interval_, 0.001);

    if (auto it = params.find("palette"); it != params.end()) {
        palette_.clear();
        for (auto token : splitCommaList(it->second)) {
            // trim whitespace
            auto trim = [](std::string& s) {
                auto notSpace = [](int ch) { return !std::isspace(ch); };
                s.erase(s.begin(), std::find_if(s.begin(), s.end(), notSpace));
                s.erase(std::find_if(s.rbegin(), s.rend(), notSpace).base(), s.end());
            };
            trim(token);
            if (token.size() == 7 && token[0] == '#') {
                palette_.push_back(parseHexColor(token));
            }
        }
        ensurePalette();
    }
}

EffectSchema DoomFirePreset::describe() const {
    EffectSchema described{
        "Doom fire",
        "ambient",
        "Retro pixel flames that flicker up from the bottom row of keys, as in the classic "
        "Doom fire effect.",
        {
            schema::real("speed", 0.1, 3.0, 0.05, 1.0,
                         "How fast the fire runs. Higher = frantic flickering; lower = slow, "
                         "lazy flames."),
            schema::real("cooling", 0.0, 0.3, 0.005, 0.05,
                         "How quickly flames lose heat as they climb. Higher = short flames that "
                         "die out low down; lower = tall flames that reach the top rows."),
            schema::real("spark_chance", 0.0, 1.0, 0.01, 0.6,
                         "How often the bottom row reignites. Higher = a steady, roaring blaze; "
                         "lower = patchy, sputtering flames with gaps."),
            schema::real("spark_intensity", 0.0, 1.5, 0.05, 1.0,
                         "How hot new sparks start. Higher = brighter, whiter flames; lower = a "
                         "dull red smoulder."),
            schema::colors("palette",
                           "#070707,#1A0C02,#330D03,#661103,#A71B04,#D12402,#F24F0F,#F78D26,"
                           "#F7C35C,#FFF3A1",
                           "Colours from coldest to hottest. The first is used for burnt-out "
                           "keys, the last for the hottest flame tips."),
            schema::real("step_interval", 0.005, 0.2, 0.005, 0.015,
                         "Seconds between fire updates (before speed is applied). Higher = "
                         "choppier, slower-moving flames; lower = smoother but more CPU.")
                .in("Advanced"),
        },
    };
    fx_.extendSchema(described);
    return described;
}

void DoomFirePreset::render(const KeyboardModel& model,
                            double time_seconds,
                            KeyColorFrame& frame) {
    const auto presses = fx_.update(model);

    const std::size_t key_count = model.keyCount();
    if (frame.size() != key_count) {
        frame.resize(key_count);
    }

    if (!grid_built_) {
        buildGrid(model);
    }
    ensurePalette();

    if (!grid_built_ || heat_.empty()) {
        frame.fill({0, 0, 0});
        return;
    }

    // Keys catch fire. The simulation moves heat up a row every step (about
    // 15 ms), so a one-off burst would be gone before the next frame showed
    // it: instead a pressed key burns as a fuel source for a moment, fading,
    // and the flames it feeds climb the board above it. A held key keeps
    // burning until released.
    for (const auto& press : presses) {
        burning_.push_back({press.key_index, kBurnSeconds});
    }

    if (last_time_ == 0.0) {
        last_time_ = time_seconds;
    }
    double delta = time_seconds - last_time_;
    if (delta < 0.0) {
        delta = 0.0;
    }
    simulate(delta);
    last_time_ = time_seconds;

    for (auto& burn : burning_) {
        igniteKey(burn.key, spark_intensity_ * std::clamp(burn.remaining / kBurnSeconds, 0.0, 1.0));
        burn.remaining -= delta;
    }
    burning_.erase(std::remove_if(burning_.begin(), burning_.end(),
                                  [](const Burn& b) { return b.remaining <= 0.0; }),
                   burning_.end());
    for (std::size_t key : fx_.held()) {
        igniteKey(key, 0.9 * spark_intensity_);
    }

    for (std::size_t key = 0; key < key_count; ++key) {
        RgbColor color{0, 0, 0};
        if (key < key_to_cell_.size()) {
            int cell = key_to_cell_[key];
            if (cell >= 0 && cell < static_cast<int>(heat_.size())) {
                color = colorForHeat(heat_[cell]);
            }
        }
        frame.setColor(key, color);
    }

    fx_.apply(frame, ReactiveFx::brightest(palette_, RgbColor{255, 220, 120}));
}

// The fire burns up the physical board: base row at the bottom (Ctrl, Space),
// flames rising toward Esc and the F keys. The layout file lists keys in
// packet order -- physical columns -- so this goes through GameBoard rather
// than reading the file's rows as rows, which made the fire burn sideways
// from the right-hand column.
void DoomFirePreset::buildGrid(const KeyboardModel& model) {
    GameBoard board;
    board.build(model);
    rows_ = static_cast<std::size_t>(std::max(0, board.height()));
    cols_ = static_cast<std::size_t>(std::max(0, board.width()));
    if (rows_ == 0 || cols_ == 0) {
        grid_built_ = false;
        return;
    }

    const std::size_t cell_count = rows_ * cols_;
    cell_to_key_.assign(cell_count, -1);
    key_to_cell_.assign(model.keyCount(), -1);

    for (std::size_t r = 0; r < rows_; ++r) {
        for (std::size_t c = 0; c < cols_; ++c) {
            if (const auto key = board.index(static_cast<int>(c), static_cast<int>(r))) {
                const std::size_t cell = r * cols_ + c;
                cell_to_key_[cell] = static_cast<int>(*key);
                key_to_cell_[*key] = static_cast<int>(cell);
            }
        }
    }

    heat_.assign(cell_count, 0.0);
    grid_built_ = true;
}

void DoomFirePreset::igniteKey(std::size_t key, double heat) {
    if (!grid_built_ || key >= key_to_cell_.size() || key_to_cell_[key] < 0) {
        return;
    }
    const auto cell = static_cast<std::size_t>(key_to_cell_[key]);
    const std::size_t r = cell / cols_;
    const std::size_t c = cell % cols_;
    auto warm = [&](std::size_t rr, std::size_t cc, double amount) {
        if (rr >= rows_ || cc >= cols_) return;
        double& h = heat_[rr * cols_ + cc];
        h = std::max(h, std::clamp(amount, 0.0, 1.0));
    };
    warm(r, c, heat);
    // A little fuel around it so the flame has body, not a single pixel.
    warm(r + 1, c, heat * 0.8);
    if (c > 0) warm(r, c - 1, heat * 0.55);
    warm(r, c + 1, heat * 0.55);
}


void DoomFirePreset::ensurePalette() {
    if (!palette_.empty()) {
        return;
    }
    constexpr const char* DEFAULT_PALETTE[] = {
        "#070707", "#1a0c02", "#330d03", "#661103", "#a71b04",
        "#d12402", "#f24f0f", "#f78d26", "#f7c35c", "#fff3a1"
    };
    for (const char* hex : DEFAULT_PALETTE) {
        palette_.push_back(parseHexColor(hex));
    }
}

void DoomFirePreset::simulate(double delta_seconds) {
    const double effective_speed = std::max(0.01, speed_);
    accumulator_ += delta_seconds * effective_speed;
    const double fixed_step = std::max(0.001, step_interval_);
    while (accumulator_ >= fixed_step) {
        igniteBaseRow();
        propagateFlames();
        accumulator_ -= fixed_step;
    }
}

void DoomFirePreset::igniteBaseRow() {
    if (!grid_built_ || rows_ == 0) {
        return;
    }
    const std::size_t base_row = rows_ - 1;
    const std::size_t offset = base_row * cols_;
    for (std::size_t c = 0; c < cols_; ++c) {
        const std::size_t cell = offset + c;
        if (cell >= heat_.size()) {
            continue;
        }
        if (cell_to_key_[cell] < 0) {
            continue;
        }
        double value = heat_[cell];
        value = std::max(0.0, value - cooling_ * (0.5 + 0.5 * dist_(rng_)));
        if (dist_(rng_) < spark_chance_) {
            value = spark_intensity_ * (0.6 + 0.4 * dist_(rng_));
        }
        heat_[cell] = std::clamp(value, 0.0, 1.0);
    }
}

void DoomFirePreset::propagateFlames() {
    if (!grid_built_ || rows_ < 2) {
        return;
    }

    for (std::size_t r = 0; r + 1 < rows_; ++r) {
        for (std::size_t c = 0; c < cols_; ++c) {
            const std::size_t dest_cell = r * cols_ + c;
            if (dest_cell >= heat_.size()) {
                continue;
            }
            if (cell_to_key_[dest_cell] < 0) {
                continue;
            }
            std::size_t src_col = c;
            const int shift = static_cast<int>(std::floor(dist_(rng_) * 3.0)) - 1; // -1,0,1
            const int shifted = static_cast<int>(src_col) + shift;
            if (shifted >= 0 && shifted < static_cast<int>(cols_)) {
                src_col = static_cast<std::size_t>(shifted);
            }
            const std::size_t src_cell = (r + 1) * cols_ + src_col;
            if (src_cell >= heat_.size()) {
                continue;
            }
            double h = heat_[src_cell];
            h = std::max(0.0, h - cooling_ * dist_(rng_));
            heat_[dest_cell] = std::clamp(h, 0.0, 1.0);
        }
    }
}

RgbColor DoomFirePreset::colorForHeat(double heat) const {
    if (palette_.empty()) {
        return {0, 0, 0};
    }
    heat = std::clamp(heat, 0.0, 1.0);
    const double pos = heat * (palette_.size() - 1);
    const std::size_t i0 = static_cast<std::size_t>(std::floor(pos));
    const std::size_t i1 = std::min(i0 + 1, palette_.size() - 1);
    const double t = pos - static_cast<double>(i0);
    const auto& a = palette_[i0];
    const auto& b = palette_[i1];
    auto lerp8 = [](std::uint8_t u, std::uint8_t v, double f) {
        return static_cast<std::uint8_t>(std::clamp<int>(static_cast<int>(std::lround(u + (v - u) * f)), 0, 255));
    };
    return {lerp8(a.r, b.r, t), lerp8(a.g, b.g, t), lerp8(a.b, b.b, t)};
}

RgbColor DoomFirePreset::parseHexColor(const std::string& value) {
    if (value.size() != 7 || value.front() != '#') {
        return {255, 255, 255};
    }
    auto hexValue = [](char ch) -> int {
        if (ch >= '0' && ch <= '9') return ch - '0';
        char upper = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        if (upper >= 'A' && upper <= 'F') return 10 + (upper - 'A');
        return 0;
    };
    auto hexComponent = [&](std::size_t idx) -> std::uint8_t {
        return static_cast<std::uint8_t>((hexValue(value[idx]) << 4) | hexValue(value[idx + 1]));
    };
    return {hexComponent(1), hexComponent(3), hexComponent(5)};
}

void DoomFirePreset::setKeyActivityProvider(KeyActivityProviderPtr provider) {
    fx_.attach(std::move(provider));
}

}  // namespace kb::cfg
