#include "keyboard_configurator/matrix_rain_preset.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <random>

#include "keyboard_configurator/key_color_frame.hpp"
#include "keyboard_configurator/keyboard_model.hpp"

namespace kb::cfg {

namespace {

std::mt19937& rng() {
    static std::mt19937 gen{std::random_device{}()};
    return gen;
}

double uniform(double low, double high) {
    return std::uniform_real_distribution<double>(low, high)(rng());
}

}  // namespace

void MatrixRainPreset::configure(const ParameterMap& params) {
    fx_.configure(params);
    auto number = [&](const char* key, double& target, double minimum) {
        if (auto it = params.find(key); it != params.end()) {
            try {
                target = std::max(minimum, std::stod(it->second));
            } catch (...) {
            }
        }
    };
    number("speed", speed_, 0.1);
    number("tail", tail_, 1.0);
    number("speed_variance", speed_variance_, 0.0);

    if (auto it = params.find("density"); it != params.end()) {
        try {
            density_ = std::clamp(std::stod(it->second), 0.0, 1.0);
        } catch (...) {
        }
    }
    if (auto it = params.find("direction"); it != params.end()) {
        std::string dir = it->second;
        std::transform(dir.begin(), dir.end(), dir.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        horizontal_ = (dir == "right" || dir == "left" || dir == "horizontal");
        reverse_ = (dir == "left" || dir == "up");
        // Recompute lanes: the travel axis changed.
        lanes_built_ = false;
    }

    if (auto it = params.find("color_head"); it != params.end()) {
        color_head_ = color::hex(it->second, color_head_);
    }
    if (auto it = params.find("color_tail"); it != params.end()) {
        color_tail_ = color::hex(it->second, color_tail_);
    }
    if (auto it = params.find("background"); it != params.end()) {
        color_background_ = color::hex(it->second, color_background_);
    }
}

EffectSchema MatrixRainPreset::describe() const {
    EffectSchema described{
        "Matrix rain",
        "ambient",
        "Drops of light with a bright head and fading tail fall down the keyboard, like the "
        "falling code in The Matrix.",
        {
            schema::choice("direction", {"down", "up", "right", "left"}, "down",
                           "Which way the drops travel. Down falls from the top row to the "
                           "bottom and up rises from the bottom; right and left run them along "
                           "the rows like a ticker, which suits a wide keyboard."),
            schema::real("speed", 0.5, 20.0, 0.5, 6.0,
                         "How fast drops travel, in keys per second. Higher = rushing rain; "
                         "lower = a slow trickle."),
            schema::real("speed_variance", 0.0, 1.0, 0.05, 0.5,
                         "How much drops differ in speed. 0 = every drop falls in step; higher = "
                         "a mix of fast and slow drops."),
            schema::real("density", 0.0, 1.0, 0.01, 0.6,
                         "How much of the board is raining at once. Higher = heavy rain with "
                         "short gaps; lower = the odd drop here and there."),
            schema::real("tail", 1.0, 10.0, 0.5, 3.0,
                         "Length of the fading trail behind each drop, in keys. Higher = long "
                         "streaks; 1 = short blips."),
            schema::color("color_head", "#C8FFC8",
                          "The colour of the leading key of each drop. Usually the brightest, "
                          "palest shade."),
            schema::color("color_tail", "#00FF46",
                          "The colour of the trail, which fades into the background towards its "
                          "end."),
            schema::color("background", "#000800",
                          "The colour of keys with no drop on them."),
        },
    };
    fx_.extendSchema(described);
    return described;
}

void MatrixRainPreset::ensureLanes(const KeyboardModel& model) {
    if (lanes_built_ && board_.width() > 0) {
        return;
    }
    board_.build(model);

    // One drop per lane; a lane is a column (falling or rising) or a row (ticker).
    const int lane_count = horizontal_ ? board_.height() : board_.width();
    const int travel = horizontal_ ? board_.width() : board_.height();

    lanes_.assign(static_cast<std::size_t>(std::max(0, lane_count)), Drop{});
    for (auto& drop : lanes_) {
        drop.active = uniform(0.0, 1.0) < density_;
        // Stagger the start so they do not all fall in lockstep.
        drop.position = uniform(-static_cast<double>(travel), static_cast<double>(travel));
        drop.speed = speed_ * uniform(1.0 - speed_variance_ * 0.5, 1.0 + speed_variance_ * 0.5);
        drop.length = std::max(1.0, tail_ * uniform(0.6, 1.4));
        drop.respawn_at = 0.0;
    }
    lanes_built_ = true;
}

void MatrixRainPreset::render(const KeyboardModel& model, double time_seconds,
                              KeyColorFrame& frame) {
    const auto presses = fx_.update(model);

    if (frame.size() != model.keyCount()) {
        frame.resize(model.keyCount());
    }
    frame.fill(color_background_);

    ensureLanes(model);
    if (lanes_.empty()) {
        return;
    }

    // Typing makes it rain: each press drops a fresh streak from that key,
    // down its own lane, replacing whatever was falling there.
    for (const auto& press : presses) {
        double kx = 0.0, ky = 0.0;
        if (!fx_.position(press.key_index, kx, ky)) {
            continue;
        }
        const auto lane = static_cast<std::size_t>(horizontal_ ? ky : kx);
        if (lane >= lanes_.size()) {
            continue;
        }
        Drop& drop = lanes_[lane];
        drop.active = true;
        // Positions count from the edge drops enter at.
        const double along = horizontal_ ? kx : ky;
        const double travel = horizontal_ ? board_.width() : board_.height();
        drop.position = reverse_ ? travel - 1.0 - along : along;
        drop.speed = speed_ * 1.25;
        drop.length = std::max(1.0, tail_ * 1.2);
    }

    // Clamp at a quarter second (a stall), not 0.1: at the usual 100 ms frame
    // interval a 0.1 cap shaved time off nearly every frame and slowed the rain.
    const double dt = (last_time_ < 0.0) ? 0.0 : std::clamp(time_seconds - last_time_, 0.0, 0.25);
    last_time_ = time_seconds;

    const int travel = horizontal_ ? board_.width() : board_.height();

    for (std::size_t lane = 0; lane < lanes_.size(); ++lane) {
        Drop& drop = lanes_[lane];

        if (!drop.active) {
            // Wait out the gap, then enter again from just off the edge.
            if (time_seconds >= drop.respawn_at && uniform(0.0, 1.0) < density_) {
                drop.active = true;
                drop.position = -uniform(0.0, 2.0);
                drop.speed = speed_ * uniform(1.0 - speed_variance_ * 0.5, 1.0 + speed_variance_ * 0.5);
                drop.length = std::max(1.0, tail_ * uniform(0.6, 1.4));
            }
            continue;
        }

        drop.position += drop.speed * dt;
        if (drop.position - drop.length > travel) {
            drop.active = false;
            drop.respawn_at = time_seconds + uniform(0.1, 1.5);
            continue;
        }

        // Paint the head and its fading tail at the drop's exact position,
        // not the key it has most nearly reached: the cell the head is
        // entering lights in proportion to how far in it is, so at 10 fps a
        // drop glides down the board instead of jumping a key at a time.
        const int first = static_cast<int>(std::floor(drop.position - drop.length - 1.0));
        const int last = static_cast<int>(std::ceil(drop.position)) + 1;
        for (int step = std::max(0, first); step <= std::min(travel - 1, last); ++step) {
            const double d = drop.position - step;  // > 0: behind the head
            if (d <= -1.0 || d > drop.length + 1.0) {
                continue;
            }
            // Drops count forward from where they enter; up and left enter at
            // the far edge.
            const int cell = reverse_ ? travel - 1 - step : step;
            const int x = horizontal_ ? cell : static_cast<int>(lane);
            const int y = horizontal_ ? static_cast<int>(lane) : cell;
            const auto index = board_.index(x, y);
            if (!index) {
                continue;
            }

            RgbColor color;
            if (d < 0.0) {
                // The cell being entered: the head's leading edge.
                color = mixColors(color_background_, color_head_, 1.0 + d);
            } else if (d < 1.0) {
                // The head itself, handing over to the tail as it leaves.
                color = mixColors(color_tail_, color_head_, 1.0 - d);
            } else {
                const double fade = 1.0 - (d - 1.0) / (drop.length + 1.0);
                color = mixColors(color_background_, color_tail_, std::clamp(fade, 0.0, 1.0));
            }
            // Max per channel, so two drops crossing (a typed one through an
            // ambient one) do not erase each other.
            const RgbColor current = frame.color(*index);
            color = {std::max(current.r, color.r), std::max(current.g, color.g),
                     std::max(current.b, color.b)};
            frame.setColor(*index, color);
        }
    }

    fx_.apply(frame, color_head_);
}

void MatrixRainPreset::setKeyActivityProvider(KeyActivityProviderPtr provider) {
    fx_.attach(std::move(provider));
}

}  // namespace kb::cfg
