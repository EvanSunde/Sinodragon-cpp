#include "keyboard_configurator/audio_preset.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <complex>
#include <iostream>
#include <mutex>
#include <thread>

#include "keyboard_configurator/effect_schema.hpp"
#include "keyboard_configurator/subprocess.hpp"

namespace kb::cfg {

namespace {

constexpr int kRate = 16000;
constexpr int kFft = 1024;  // 64 ms window, 15.6 Hz bins
constexpr int kHop = 512;   // a new analysis every 32 ms
constexpr double kPi = 3.14159265358979323846;

void fft(std::vector<std::complex<double>>& a) {
    const std::size_t n = a.size();
    for (std::size_t i = 1, j = 0; i < n; ++i) {
        std::size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (std::size_t len = 2; len <= n; len <<= 1) {
        const double ang = -2.0 * kPi / static_cast<double>(len);
        const std::complex<double> wl(std::cos(ang), std::sin(ang));
        for (std::size_t i = 0; i < n; i += len) {
            std::complex<double> w(1.0);
            for (std::size_t j = 0; j < len / 2; ++j) {
                const auto u = a[i + j], v = a[i + j + len / 2] * w;
                a[i + j] = u + v;
                a[i + j + len / 2] = u - v;
                w *= wl;
            }
        }
    }
}

class Capture {
public:
    static Capture& get() {
        static Capture instance;
        return instance;
    }

    AudioSpectrum::Snapshot sample() {
        last_use_.store(now());
        if (!started_.exchange(true)) thread_ = std::thread(&Capture::run, this);
        std::lock_guard<std::mutex> lock(mutex_);
        return snapshot_;
    }

    ~Capture() {
        quit_.store(true);
        if (thread_.joinable()) thread_.join();
    }

private:
    static double now() {
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    void run() {
        // Log-spaced band edges, 40 Hz .. 7 kHz, as FFT bins.
        std::array<int, AudioSpectrum::kBands + 1> edges{};
        for (int b = 0; b <= AudioSpectrum::kBands; ++b) {
            const double hz = 40.0 * std::pow(7000.0 / 40.0, static_cast<double>(b) / AudioSpectrum::kBands);
            edges[static_cast<std::size_t>(b)] = std::max(1, static_cast<int>(hz / (static_cast<double>(kRate) / kFft)));
        }
        for (int b = 1; b <= AudioSpectrum::kBands; ++b) {
            edges[static_cast<std::size_t>(b)] = std::max(edges[static_cast<std::size_t>(b)], edges[static_cast<std::size_t>(b) - 1] + 1);
        }
        std::vector<double> window(kFft), ring(kFft, 0.0);
        for (int i = 0; i < kFft; ++i) window[static_cast<std::size_t>(i)] = 0.5 - 0.5 * std::cos(2.0 * kPi * i / (kFft - 1));
        std::vector<std::complex<double>> spectrum(kFft);
        std::array<double, AudioSpectrum::kBands> smooth{};
        double agc = 1e-3;
        bool warned = false;

        ChildProcess parec;
        std::vector<char> raw;
        while (!quit_.load()) {
            const bool wanted = now() - last_use_.load() < 3.0;
            if (!wanted) {
                if (parec.running()) {
                    parec.stop();
                    std::lock_guard<std::mutex> lock(mutex_);
                    snapshot_ = {};
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(250));
                continue;
            }
            if (!parec.running()) {
                if (!parec.start({"parec", "--device=@DEFAULT_MONITOR@", "--format=s16le", "--rate=16000",
                                  "--channels=1", "--latency-msec=30"})) {
                    if (!warned) std::cerr << "[Audio] parec not available; the audio layer stays still.\n";
                    warned = true;
                    std::this_thread::sleep_for(std::chrono::seconds(5));
                    continue;
                }
                raw.clear();
            }
            char chunk[2048];
            const long n = parec.read(chunk, sizeof chunk, 200);
            if (n < 0) {
                parec.stop();  // the audio server went away; try again shortly
                std::this_thread::sleep_for(std::chrono::seconds(1));
                continue;
            }
            raw.insert(raw.end(), chunk, chunk + n);
            while (raw.size() >= kHop * 2) {
                std::move(ring.begin() + kHop, ring.end(), ring.begin());
                for (int i = 0; i < kHop; ++i) {
                    const auto lo = static_cast<unsigned char>(raw[static_cast<std::size_t>(2 * i)]);
                    const auto hi = static_cast<signed char>(raw[static_cast<std::size_t>(2 * i + 1)]);
                    ring[static_cast<std::size_t>(kFft - kHop + i)] = static_cast<double>((hi << 8) | lo) / 32768.0;
                }
                raw.erase(raw.begin(), raw.begin() + kHop * 2);

                for (int i = 0; i < kFft; ++i) spectrum[static_cast<std::size_t>(i)] = ring[static_cast<std::size_t>(i)] * window[static_cast<std::size_t>(i)];
                fft(spectrum);
                std::array<double, AudioSpectrum::kBands> bands{};
                double loudest = 0.0;
                for (int b = 0; b < AudioSpectrum::kBands; ++b) {
                    double sum = 0.0;
                    for (int k = edges[static_cast<std::size_t>(b)]; k < edges[static_cast<std::size_t>(b) + 1] && k < kFft / 2; ++k) {
                        sum += std::norm(spectrum[static_cast<std::size_t>(k)]);
                    }
                    // Treble carries less energy than bass; tilt it up so all
                    // columns move, as the ear hears them.
                    bands[static_cast<std::size_t>(b)] = std::sqrt(sum) * (1.0 + 0.35 * b);
                    loudest = std::max(loudest, bands[static_cast<std::size_t>(b)]);
                }
                // True silence stays still: below this nothing is playing,
                // and the gain must not blow the noise floor up into bars.
                if (loudest < 0.01) bands.fill(0.0);
                // Automatic gain: quick to duck, slow to recover, so quiet
                // passages still move and loud ones never pin at the top.
                agc = loudest > agc ? agc + (loudest - agc) * 0.5 : agc * 0.995;
                agc = std::max(agc, 0.05);
                AudioSpectrum::Snapshot snap;
                for (int b = 0; b < AudioSpectrum::kBands; ++b) {
                    const double v = std::sqrt(std::clamp(bands[static_cast<std::size_t>(b)] / agc, 0.0, 1.0));
                    double& s = smooth[static_cast<std::size_t>(b)];
                    s = v > s ? s + (v - s) * 0.6 : s * 0.82;  // fast attack, gentle fall
                    snap.bands[static_cast<std::size_t>(b)] = s;
                }
                snap.bass = (smooth[0] + smooth[1] + smooth[2]) / 3.0;
                snap.live = true;
                std::lock_guard<std::mutex> lock(mutex_);
                snapshot_ = snap;
            }
        }
        parec.stop();
    }

    std::mutex mutex_;
    AudioSpectrum::Snapshot snapshot_;
    std::atomic<double> last_use_{0.0};
    std::atomic<bool> started_{false};
    std::atomic<bool> quit_{false};
    std::thread thread_;
};

}  // namespace

AudioSpectrum::Snapshot AudioSpectrum::sample() { return Capture::get().sample(); }

void AudioPreset::configure(const ParameterMap& params) {
    if (auto it = params.find("colors"); it != params.end()) {
        auto parsed = color::palette(it->second);
        if (!parsed.empty()) colors_ = std::move(parsed);
    }
    if (auto it = params.find("background"); it != params.end()) background_ = color::hex(it->second, background_);
    if (auto it = params.find("peak"); it != params.end()) peak_color_ = color::hex(it->second, peak_color_);
    if (auto it = params.find("mode"); it != params.end()) mode_ = it->second == "pulse" ? "pulse" : "bars";
    if (auto it = params.find("peaks"); it != params.end()) peaks_ = it->second != "false" && it->second != "0";
    param::number(params, "gain", gain_);
    gain_ = std::clamp(gain_, 0.2, 4.0);
    ramp_.setStops(colors_);
}

void AudioPreset::render(const KeyboardModel& model, double t, KeyColorFrame& frame) {
    if (frame.size() != model.keyCount()) frame.resize(model.keyCount());
    board_.ensure(model);
    frame.fill(background_);
    const auto snap = AudioSpectrum::sample();
    const double dt = last_time_ < 0.0 ? 0.0 : std::clamp(t - last_time_, 0.0, 0.25);
    last_time_ = t;
    const double rows = std::max(1.0, board_.height);

    if (mode_ == "pulse") {
        const double bass = std::clamp(snap.bass * gain_, 0.0, 1.0);
        for (std::size_t k = 0; k < board_.keys; ++k) {
            // From the middle outwards, so a beat blooms rather than blinks.
            const double dx = (board_.x[k] - board_.width / 2.0) / (board_.width / 2.0);
            const double dy = (board_.y[k] - rows / 2.0) / (rows / 2.0);
            const double reach = bass * 1.3 - std::sqrt(dx * dx + dy * dy * 0.5) * 0.6;
            const double v = std::clamp(reach, 0.0, 1.0);
            frame.setColor(k, ColorRamp::mix(background_, ramp_.at(v), std::min(1.0, v * 1.4)));
        }
        return;
    }

    for (int b = 0; b < AudioSpectrum::kBands; ++b) {
        const double level = std::clamp(snap.bands[static_cast<std::size_t>(b)] * gain_, 0.0, 1.0) * rows;
        double& peak = peak_[static_cast<std::size_t>(b)];
        peak = std::max(level, peak - dt * 4.0);  // falls 4 rows a second
    }
    for (std::size_t k = 0; k < board_.keys; ++k) {
        const int col = std::clamp(static_cast<int>(std::lround(board_.x[k] / std::max(1.0, board_.width - 1.0) *
                                                                (AudioSpectrum::kBands - 1))),
                                   0, AudioSpectrum::kBands - 1);
        const double level = std::clamp(snap.bands[static_cast<std::size_t>(col)] * gain_, 0.0, 1.0) * rows;
        const double from_bottom = rows - 1.0 - board_.y[k];  // 0 on the bottom row
        // The top of a bar lights in proportion, so bars rise smoothly.
        const double fill = std::clamp(level - from_bottom, 0.0, 1.0);
        RgbColor c = background_;
        if (fill > 0.0) c = ColorRamp::mix(background_, ramp_.at(from_bottom / std::max(1.0, rows - 1.0)), fill);
        if (peaks_) {
            const double peak = peak_[static_cast<std::size_t>(col)];
            if (peak > 0.5 && std::fabs(peak - 0.5 - from_bottom) < 0.5) c = ColorRamp::mix(c, peak_color_, 0.6);
        }
        frame.setColor(k, c);
    }
}

EffectSchema AudioPreset::describe() const {
    return {"Audio visualiser", "reactive",
            "What's playing, as spectrum bars up the columns or a pulse from the middle. Listens "
            "only while this layer is shown.",
            {
                schema::choice("mode", {"bars", "pulse"}, "bars",
                               "bars: a spectrum analyser, bass on the left. pulse: the whole board "
                               "blooms from the middle with the beat."),
                schema::colors("colors", "#003CA0,#00C8FF,#FF3CC8",
                               "Bottom of a bar to its top (bars), or quiet to loud (pulse)."),
                schema::color("background", "#020206", "The board where nothing is playing."),
                schema::color("peak", "#FFFFFF", "The little markers that hold each bar's peak and fall."),
                schema::flag("peaks", true, "Show falling peak markers above the bars."),
                schema::real("gain", 0.2, 4.0, 0.05, 1.0,
                             "Sensitivity on top of the automatic gain. Raise it if the bars stay "
                             "low; lower it if they pin at the top."),
            }};
}

}  // namespace kb::cfg
