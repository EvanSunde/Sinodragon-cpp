#include "keyboard_configurator/runtime.hpp"

#include "keyboard_configurator/theme.hpp"
#include "keyboard_configurator/color_ramp.hpp"
#include "keyboard_configurator/subprocess.hpp"

#include <algorithm>
#include <cmath>
#include <cctype>
#include <optional>
#include <iostream>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <sstream>
#include <tuple>

#include "keyboard_configurator/config_model.hpp"
#include "keyboard_configurator/config_watcher.hpp"
#include "keyboard_configurator/retry_helper.hpp"
#include "keyboard_configurator/game_preset.hpp"
#include "keyboard_configurator/pomodoro_preset.hpp"

namespace kb::cfg {

namespace {

std::string trimCopy(const std::string& in) {
    const auto begin = in.find_first_not_of(" \t\r\n");
    if (begin == std::string::npos) {
        return {};
    }
    const auto end = in.find_last_not_of(" \t\r\n");
    return in.substr(begin, end - begin + 1);
}

// Splits "set 3 speed 0.9" into ("set", "3 speed 0.9") so that a command can
// decide for itself how to treat the rest of the line. The old CLI read every
// argument with >>, which meant a value could never contain a space.
std::pair<std::string, std::string> splitCommand(const std::string& line) {
    const std::string trimmed = trimCopy(line);
    const auto space = trimmed.find_first_of(" \t");
    if (space == std::string::npos) {
        return {trimmed, {}};
    }
    return {trimmed.substr(0, space), trimCopy(trimmed.substr(space + 1))};
}

bool parseIndex(const std::string& text, std::size_t& out) {
    try {
        std::size_t consumed = 0;
        const long long value = std::stoll(text, &consumed);
        if (consumed != text.size() || value < 0) {
            return false;
        }
        out = static_cast<std::size_t>(value);
        return true;
    } catch (...) {
        return false;
    }
}

// Parses "30s", "5m", "1h" or a bare number of seconds. Returns false when the
// text is not a duration at all.
bool parseDuration(const std::string& text, std::chrono::seconds& out) {
    if (text.empty()) {
        return false;
    }
    double scale = 1.0;
    std::string digits = text;
    const char suffix = static_cast<char>(std::tolower(static_cast<unsigned char>(text.back())));
    if (suffix == 's' || suffix == 'm' || suffix == 'h') {
        digits = text.substr(0, text.size() - 1);
        scale = (suffix == 'm') ? 60.0 : (suffix == 'h') ? 3600.0 : 1.0;
    }
    try {
        std::size_t consumed = 0;
        const double value = std::stod(digits, &consumed);
        if (consumed != digits.size() || value <= 0.0) {
            return false;
        }
        out = std::chrono::seconds(static_cast<long long>(value * scale));
        return out.count() > 0;
    } catch (...) {
        return false;
    }
}

}  // namespace

Runtime::Runtime(RuntimeConfig config, std::string config_path, const ConfigLoader& loader)
    : model_(std::move(config.model)),
      transport_(std::move(config.transport)),
      loader_(loader),
      engine_(model_, *transport_),
      key_activity_(std::make_shared<KeyActivityProvider>(model_.keyCount())),
      system_state_(std::make_shared<SystemState>()),
      chroma_state_(std::make_shared<ChromaState>()),
      chroma_config_(config.chroma),
      config_path_(std::move(config_path)),
      preset_parameters_(std::move(config.preset_parameters)),
      config_warnings_(std::move(config.warnings)),
      hypr_(std::move(config.hypr)) {
    frame_interval_ms_.store(std::max(1, static_cast<int>(config.frame_interval.count())));
    reactive_frame_interval_ms_.store(config.reactive_frame_interval_ms);
    min_send_interval_ms_.store(config.min_send_interval_ms);
    transition_ms_.store(config.transition_ms);
    setLedCorrectionLocked(config.color_balance, config.gamma);
    applyIndicatorsLocked(config.indicators, config.night);
    brightness_.store(std::clamp(config.brightness, 0, 100));
    watch_config_on_start_ = config.config_watch_mode;
    theme_source_ = config.theme_source;
    theme_used_ = config.theme_used;
    theme_colors_ = config.theme_colors;
    theme_ = config.theme;

    engine_.setKeyActivityProvider(key_activity_);
    engine_.setSystemState(system_state_);
    engine_.setChromaState(chroma_state_);
    // A keypress wakes the render thread at once, so a reaction starts within
    // a millisecond or two of the key going down rather than up to a full
    // frame interval later.
    key_activity_->setPressListener([this] { wake(); });
    chroma_state_->setEnabled(chroma_config_.mode != "off");
    engine_.setPresets(std::move(config.presets), std::move(config.preset_masks));
    engine_.setLayerStyles(std::move(config.preset_styles));
    for (std::size_t i = 0; i < config.preset_enabled.size(); ++i) {
        engine_.setPresetEnabled(i, config.preset_enabled[i]);
    }
}

Runtime::~Runtime() {
    // The watcher thread may outlive us by a moment; it must not call back in.
    key_activity_->setPressListener(nullptr);
    stop();
}

// One attempt, no sleeping. A keyboard that is absent at startup is not an
// error: the transport reopens it on a backoff from the render thread, and the
// render loop keeps re-sending until a frame lands. Sleeping here instead
// ignored SIGTERM for minutes and then exited into a systemd restart loop.
bool Runtime::connect() {
    if (transport_->connect(model_)) {
        return true;
    }
    std::cerr << "[Runtime] Keyboard not available yet; will keep trying in the background.\n";
    return false;
}

std::optional<HyprConfig> Runtime::hyprConfig() const {
    std::lock_guard<std::mutex> guard(engine_mutex_);
    return hypr_;
}

std::size_t Runtime::presetCount() const {
    std::lock_guard<std::mutex> guard(engine_mutex_);
    return engine_.presetCount();
}

void Runtime::start() {
    if (!stop_.load()) {
        return;
    }

    // Light the keyboard up straight away rather than waiting for the first
    // window-change event, which may never arrive.
    if (hypr_ && !hypr_->default_profile.empty()) {
        std::lock_guard<std::mutex> guard(engine_mutex_);
        applyProfileLocked(hypr_->default_profile);
        profile_reason_ = "it is the default profile";
    }

    stop_.store(false);
    dirty_.store(true);
    start_time_ = std::chrono::steady_clock::now();
    render_thread_ = std::thread(&Runtime::renderLoop, this);

    if (watch_config_on_start_) {
        startConfigWatch();
    }
    startThemeWatch();
    if (indicators_.volume) startVolumeWatch();
}

void Runtime::stop() {
    stopThemeWatch();
    stopVolumeWatch();
    stopConfigWatch();

    if (stop_.exchange(true)) {
        return;
    }
    loop_cv_.notify_all();
    if (render_thread_.joinable()) {
        render_thread_.join();
    }
}

void Runtime::wake() {
    dirty_.store(true);
    loop_cv_.notify_all();
}

void Runtime::requestQuit() {
    quit_requested_.store(true);
    loop_cv_.notify_all();
}

void Runtime::renderLoop() {
    std::unique_lock<std::mutex> lock(loop_mutex_);
    // A frame the device refused (unplugged, mid-reset) is retried on every
    // tick until one lands; the transport rate-limits the actual reopen
    // attempts. Without this a static profile -- which only renders when
    // something changes -- left the keyboard dark after a replug.
    bool resend = false;
    bool force = false;
    // When the last frame went out. Frames are never sent closer together
    // than min_send_interval_ms: a keypress wakes this loop at once, and fast
    // typing on top of a 30 fps tick used to produce writes a few ms apart --
    // the keyboard's controller answered one with EPROTO and reset itself.
    auto last_push = std::chrono::steady_clock::time_point{};
    // Boot time racing ahead of steady time means the machine was suspended.
    // The keyboard is reset by USB on resume and may come back dark even
    // though its handle still works, so push the frame again.
    auto last_boot = BootClock::now();
    auto last_steady = std::chrono::steady_clock::now();
    while (!stop_.load()) {
        expireTemporaryProfileIfDue();

        const auto boot_now = BootClock::now();
        const auto steady_now = std::chrono::steady_clock::now();
        if ((boot_now - last_boot) - (steady_now - last_steady) > std::chrono::seconds(2)) {
            std::cout << "[Runtime] Resumed from suspend; refreshing the keyboard.\n";
            resend = true;
            force = true;
        }
        last_boot = boot_now;
        last_steady = steady_now;

        const auto min_gap = std::chrono::milliseconds(std::max(0, min_send_interval_ms_.load()));
        if (steady_now - last_push < min_gap) {
            // Too soon after the last frame: wait out the gap (anything that
            // woke us is still pending in dirty_), then go round again.
            loop_cv_.wait_for(lock, min_gap - (steady_now - last_push),
                              [this]() { return stop_.load(); });
            continue;
        }

        bool animated = false;
        bool reactive = false;
        bool fading = false;
        {
            std::lock_guard<std::mutex> guard(engine_mutex_);
            fading = fade_active_;
            // A configurator live edit draws instead of the profile, so it
            // decides the pace too; a crossfade animates even between two
            // static profiles.
            const EffectEngine& shown = live_engine_ ? *live_engine_ : engine_;
            animated = shown.hasAnimatedEnabled() || engine_.hasAnimatedEnabled() || fading ||
                       indicatorAnimatingLocked();
            reactive = shown.hasReactiveEnabled();
            // A static profile is re-sent as the night light drifts at dusk.
            if (std::fabs(night_.strength(std::time(nullptr)) - night_applied_) > 0.004) {
                dirty_.store(true);
            }
        }

        const bool was_dirty = dirty_.exchange(false);

        if (animated || was_dirty || resend) {
            const double elapsed =
                std::chrono::duration<double>(std::chrono::steady_clock::now() - start_time_).count();
            lock.unlock();
            resend = !renderAndPush(elapsed, force);
            force = false;
            last_push = std::chrono::steady_clock::now();
            lock.lock();
        }

        if (stop_.load()) {
            break;
        }

        // When something is animating we tick at the frame interval. When
        // nothing is, we park on the condition variable and only re-check
        // periodically, so an idle daemon costs nothing. The timeout means a
        // notify that races with the wait can never strand the loop.
        int interval_ms = std::max(1, frame_interval_ms_.load());
        // While typing on a reactive layer, tick faster so the reaction is
        // smooth; drop back to the ambient rate once the light has faded.
        const int boost_ms = reactive_frame_interval_ms_.load();
        if (reactive && boost_ms > 0 && boost_ms < interval_ms &&
            key_activity_->secondsSinceLastPress() < 3.0) {
            interval_ms = boost_ms;
        }
        // A crossfade ticks at the smooth rate too: at 100 ms it was four
        // visible steps.
        if (fading && boost_ms > 0 && boost_ms < interval_ms) {
            interval_ms = boost_ms;
        }
        const auto wait_for = animated ? std::chrono::milliseconds(interval_ms)
                                       : std::chrono::milliseconds(200);
        loop_cv_.wait_for(lock, wait_for, [this]() { return stop_.load() || dirty_.load(); });
    }
}

void Runtime::beginTransitionLocked() {
    const int ms = transition_ms_.load();
    if (ms <= 0 || last_output_.size() != model_.keyCount()) {
        fade_active_ = false;
        return;
    }
    // From whatever is showing now -- mid-fade included, so a quick second
    // switch glides on from where the first one had got to.
    fade_from_ = last_output_;
    fade_start_ = std::chrono::steady_clock::now();
    fade_active_ = true;
}

bool Runtime::renderAndPush(double time_seconds, bool force) {
    std::vector<std::uint8_t> payload;
    {
        std::lock_guard<std::mutex> guard(engine_mutex_);
        // A configurator live edit shows instead of the profile, but a game or
        // a Chroma app the user started still takes the keyboard.
        EffectEngine& source = (live_engine_ && !game_override_active_ && !chroma_override_active_)
                                   ? *live_engine_
                                   : engine_;
        source.renderFrame(time_seconds);
        const KeyColorFrame& rendered = source.frame();
        if (fade_active_ && baseOverriddenLocked()) {
            fade_active_ = false;  // a game or the overlay took over: show it now
        }
        if (fade_active_ && fade_from_.size() == rendered.size()) {
            const double length = std::max(1, transition_ms_.load()) / 1000.0;
            const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() -
                                                           fade_start_).count() / length;
            if (t >= 1.0) {
                fade_active_ = false;
                last_output_ = rendered;
            } else {
                const double eased = t * t * (3.0 - 2.0 * t);  // smoothstep
                last_output_ = rendered;
                for (std::size_t k = 0; k < rendered.size(); ++k) {
                    last_output_.setColor(k, mixColors(fade_from_.color(k), rendered.color(k), eased));
                }
            }
        } else {
            fade_active_ = false;
            last_output_ = rendered;
        }
        // What the keyboard gets: the composed frame, then indicators and
        // night light, then the LED correction for this particular keyboard.
        KeyColorFrame corrected = last_output_;
        finishFrameLocked(corrected);
        if (!led_lut_[0].empty()) {
            for (std::size_t k = 0; k < corrected.size(); ++k) {
                const RgbColor c = corrected.color(k);
                corrected.setColor(k, {led_lut_[0][c.r], led_lut_[1][c.g], led_lut_[2][c.b]});
            }
        }
        payload = model_.encodeFrame(corrected, brightness_.load() / 100.0);
        last_frame_ = last_output_.colors();
        frame_seq_.fetch_add(1);
    }
    // Device I/O happens outside the engine lock: a stalled USB write must
    // never block a command coming in from the CLI or the control socket.
    //
    // A frame identical to the one the device already shows is not sent
    // again: a held profile with nothing moving costs no USB traffic.
    if (!force && last_send_ok_ && payload == last_payload_) {
        return true;
    }
    last_send_ok_ = transport_->sendFrame(model_, payload);
    last_payload_ = std::move(payload);
    return last_send_ok_;
}

void Runtime::blank() {
    std::vector<std::uint8_t> payload;
    {
        std::lock_guard<std::mutex> guard(engine_mutex_);
        KeyColorFrame dark(model_.keyCount());
        dark.fill({0, 0, 0});
        payload = model_.encodeFrame(dark);
    }
    transport_->sendFrame(model_, payload);
}

// --- Composition -----------------------------------------------------------

bool Runtime::applyProfileLocked(const std::string& profile, bool fade) {
    if (!hypr_) {
        return false;
    }
    auto order = hypr_->profile_draw_order.find(profile);
    auto masks = hypr_->profile_masks.find(profile);
    if (order == hypr_->profile_draw_order.end() || masks == hypr_->profile_masks.end()) {
        return false;
    }

    std::vector<std::vector<bool>> resized = masks->second;
    resized.resize(engine_.presetCount(), std::vector<bool>(model_.keyCount(), true));

    const bool changed = profile != active_profile_;
    active_profile_ = profile;

    if (baseOverriddenLocked()) {
        // A game or the shortcut overlay owns the display; remember what to go
        // back to instead of showing it now.
        saved_draw_list_ = order->second;
        saved_masks_ = resized;
        saved_state_valid_ = true;
        return true;
    }

    if (fade && changed) {
        beginTransitionLocked();
    }
    current_masks_ = resized;
    current_draw_list_ = order->second;
    engine_.setPresetMasks(resized, true);
    engine_.setDrawList(order->second);
    return true;
}

namespace {

// Case-insensitive substring test, so a rule for "youtube" matches a title
// reading "YouTube".
bool containsFold(const std::string& haystack, const std::string& needle) {
    if (needle.empty()) {
        return false;
    }
    const auto it = std::search(haystack.begin(), haystack.end(), needle.begin(), needle.end(),
                                [](unsigned char a, unsigned char b) {
                                    return std::tolower(a) == std::tolower(b);
                                });
    return it != haystack.end();
}

// A title rule applies when its class (if any) matches and its text (if
// any) is in the title; at least one of the two is always set.
bool ruleMatches(const TitleRule& rule, const std::string& window_class,
                 const std::string& title) {
    if (!rule.window_class.empty() && !windowClassMatches(rule.window_class, window_class)) {
        return false;
    }
    return rule.contains.empty() || containsFold(title, rule.contains);
}

}  // namespace

void Runtime::activateProfileForWindow(const std::string& window_class, const std::string& title) {
    {
        std::lock_guard<std::mutex> guard(engine_mutex_);
        if (!hypr_) {
            return;
        }

        // Remembered for the configurator's "recently used apps".
        if (!window_class.empty()) {
            auto& seen = seen_windows_[window_class];
            seen.window_class = window_class;
            seen.title = title;
            seen.last_seen = std::chrono::duration<double>(
                                 std::chrono::system_clock::now().time_since_epoch())
                                 .count();
            ++seen.count;
            if (seen_windows_.size() > 200) {
                auto oldest = std::min_element(seen_windows_.begin(), seen_windows_.end(),
                                               [](const auto& a, const auto& b) {
                                                   return a.second.last_seen < b.second.last_seen;
                                               });
                seen_windows_.erase(oldest);
            }
        }
        focused_class_ = window_class;
        focused_title_ = title;

        std::string profile;
        std::string reason;

        // Title rules are more specific than class mappings, so they win.
        for (const auto& rule : hypr_->title_rules) {
            if (rule.profile.empty()) {
                continue;
            }
            if (ruleMatches(rule, window_class, title)) {
                profile = rule.profile;
                reason = rule.contains.empty() ? "class rule \"" + rule.window_class + "\""
                                               : "title rule \"" + rule.contains + "\"";
                break;
            }
        }

        if (profile.empty()) {
            auto it = hypr_->class_to_profile.find(window_class);
            if (it != hypr_->class_to_profile.end()) {
                profile = it->second;
                reason = window_class + " is mapped to it";
            } else {
                profile = hypr_->default_profile;
                reason = "it is the default profile";
            }
        }
        if (!temporary_profile_active_) {
            profile_reason_ = reason;
        }
        if (profile.empty()) {
            return;
        }
        if (temporary_profile_active_) {
            // A hold is in force: remember where the window wants us to go, but
            // do not go there until the hold expires.
            revert_profile_ = profile;
            return;
        }
        applyProfileLocked(profile, true);
    }
    wake();
}

std::string Runtime::shortcutForWindow(const std::string& window_class,
                                       const std::string& title) const {
    std::lock_guard<std::mutex> guard(engine_mutex_);
    if (!hypr_) {
        return {};
    }
    for (const auto& rule : hypr_->title_rules) {
        if (rule.shortcut.empty()) {
            continue;
        }
        if (ruleMatches(rule, window_class, title)) {
            return rule.shortcut;
        }
    }
    auto it = hypr_->class_to_shortcut.find(window_class);
    return (it != hypr_->class_to_shortcut.end()) ? it->second : std::string{};
}

void Runtime::activateProfile(const std::string& profile) {
    {
        std::lock_guard<std::mutex> guard(engine_mutex_);
        applyProfileLocked(profile, true);
    }
    wake();
}

void Runtime::setDrawList(const std::vector<std::size_t>& list) {
    {
        std::lock_guard<std::mutex> guard(engine_mutex_);
        if (baseOverriddenLocked()) {
            saved_draw_list_ = list;
            saved_state_valid_ = true;
        } else {
            current_draw_list_ = list;
            engine_.setDrawList(list);
        }
    }
    wake();
}

void Runtime::applyPresetMasks(const std::vector<std::vector<bool>>& masks) {
    {
        std::lock_guard<std::mutex> guard(engine_mutex_);
        if (baseOverriddenLocked()) {
            saved_masks_ = masks;
            saved_state_valid_ = true;
        } else {
            current_masks_ = masks;
            engine_.setPresetMasks(masks, true);
        }
    }
    wake();
}

void Runtime::applyPresetMask(std::size_t index, const std::vector<bool>& mask) {
    {
        std::lock_guard<std::mutex> guard(engine_mutex_);
        if (index >= engine_.presetCount()) {
            return;
        }
        if (baseOverriddenLocked()) {
            saved_masks_.resize(engine_.presetCount(), std::vector<bool>(model_.keyCount(), true));
            saved_masks_[index] = mask;
            saved_state_valid_ = true;
        } else {
            current_masks_.resize(engine_.presetCount(), std::vector<bool>(model_.keyCount(), true));
            current_masks_[index] = mask;
            engine_.setPresetMask(index, mask);
        }
    }
    wake();
}

void Runtime::applyPresetParameter(std::size_t index, const std::string& key, const std::string& value) {
    {
        std::lock_guard<std::mutex> guard(engine_mutex_);
        if (index >= engine_.presetCount()) {
            return;
        }
        preset_parameters_.resize(engine_.presetCount());
        if (preset_parameters_[index][key] == value) {
            return;
        }
        preset_parameters_[index][key] = value;
        engine_.presetAt(index).configure(preset_parameters_[index]);
    }
    wake();
}

void Runtime::setLedCorrection(const double balance[3], double gamma) {
    double clamped[3];
    for (int i = 0; i < 3; ++i) clamped[i] = std::clamp(balance[i], 0.0, 1.0);
    {
        std::lock_guard<std::mutex> guard(engine_mutex_);
        setLedCorrectionLocked(clamped, std::clamp(gamma, 1.0, 3.0));
    }
    wake();
}

void Runtime::applyIndicatorsLocked(const RuntimeConfig::Indicators& indicators, const NightConfig& night) {
    indicators_ = indicators;
    night_.configure(night);
    volume_keys_.clear();
    for (const auto& label : indicators_.volume_keys) {
        if (auto k = model_.indexForKey(label)) volume_keys_.push_back(*k);
    }
    caps_key_ = model_.indexForKey("Caps");
}

bool Runtime::indicatorAnimatingLocked() const {
    if (!volume_known_) return false;
    return std::chrono::steady_clock::now() - volume_shown_ < std::chrono::milliseconds(2100);
}

void Runtime::finishFrameLocked(KeyColorFrame& frame) {
    // Volume: a bar along the F-row for a moment after it changes, with the
    // last key partly lit for fractions; red when muted.
    if (indicators_.volume && volume_known_ && !volume_keys_.empty()) {
        const double age = std::chrono::duration<double>(std::chrono::steady_clock::now() - volume_shown_).count();
        if (age < 2.0) {
            const double alpha = age < 1.6 ? 1.0 : 1.0 - (age - 1.6) / 0.4;
            const RgbColor fill = volume_muted_ ? RgbColor{255, 40, 30} : indicators_.volume_color;
            const double filled = std::clamp(volume_level_, 0.0, 1.0) * volume_keys_.size();
            for (std::size_t i = 0; i < volume_keys_.size(); ++i) {
                const std::size_t k = volume_keys_[i];
                if (k >= frame.size()) continue;
                const RgbColor base = frame.color(k);
                const RgbColor empty = mixColors({0, 0, 0}, base, 0.15);
                const double lit = std::clamp(filled - static_cast<double>(i), 0.0, 1.0);
                const RgbColor want = ColorRamp::mix(empty, volume_muted_ ? mixColors({0, 0, 0}, fill, 0.5) : fill, lit);
                frame.setColor(k, mixColors(base, want, alpha));
            }
        }
    }
    // Caps Lock: its key lit while on, over any profile.
    if (indicators_.caps_lock && caps_key_ && *caps_key_ < frame.size() && key_activity_->capsLock()) {
        frame.setColor(*caps_key_, *indicators_.caps_lock);
    }
    // Night light: warm white point and a little dimming, by the sun.
    const double s = night_.strength(std::time(nullptr));
    night_applied_ = s;
    if (s > 0.001) {
        double m[3];
        night_.multipliers(s, m);
        for (std::size_t k = 0; k < frame.size(); ++k) {
            const RgbColor c = frame.color(k);
            frame.setColor(k, {static_cast<std::uint8_t>(std::lround(c.r * m[0])),
                               static_cast<std::uint8_t>(std::lround(c.g * m[1])),
                               static_cast<std::uint8_t>(std::lround(c.b * m[2]))});
        }
    }
}

void Runtime::startVolumeWatch() {
    if (volume_watch_enabled_.exchange(true)) return;
    volume_thread_ = std::thread([this]() {
        // `pactl subscribe` sleeps until something changes, so this costs
        // nothing while the volume is left alone. Only sink changes count;
        // the level is then read once and shown if it actually moved.
        auto query = [this]() {
            const std::string out = ChildProcess::capture({"wpctl", "get-volume", "@DEFAULT_AUDIO_SINK@"});
            double level = 0.0;
            if (std::sscanf(out.c_str(), "Volume: %lf", &level) != 1) return;
            const bool muted = out.find("MUTED") != std::string::npos;
            bool changed = false;
            {
                std::lock_guard<std::mutex> guard(engine_mutex_);
                changed = volume_known_ && (std::fabs(level - volume_level_) > 0.004 || muted != volume_muted_);
                volume_level_ = level;
                volume_muted_ = muted;
                if (changed) volume_shown_ = std::chrono::steady_clock::now();
                volume_known_ = true;
            }
            if (changed) wake();
        };
        while (volume_watch_enabled_.load()) {
            ChildProcess subscribe;
            if (!subscribe.start({"pactl", "subscribe"})) {
                std::cerr << "[Indicators] pactl not available; no volume bar.\n";
                return;
            }
            query();  // the baseline: not shown
            std::string line;
            while (volume_watch_enabled_.load() && subscribe.running()) {
                if (subscribe.readLine(line, 300)) {
                    if (line.find("'change' on sink #") != std::string::npos) query();
                } else if (subscribe.finished()) {
                    break;  // pactl exited (audio server restarted): start again
                }
            }
            subscribe.stop();
            for (int i = 0; i < 20 && volume_watch_enabled_.load(); ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
        }
    });
}

void Runtime::stopVolumeWatch() {
    if (!volume_watch_enabled_.exchange(false)) return;
    if (volume_thread_.joinable()) volume_thread_.join();
}

void Runtime::setLedCorrectionLocked(const double balance[3], double gamma) {
    const bool neutral = balance[0] >= 1.0 && balance[1] >= 1.0 && balance[2] >= 1.0 && gamma <= 1.0;
    for (int ch = 0; ch < 3; ++ch) {
        led_lut_[ch].clear();
        if (neutral) continue;
        led_lut_[ch].resize(256);
        for (int v = 0; v < 256; ++v) {
            const double out = 255.0 * balance[ch] * std::pow(v / 255.0, gamma);
            led_lut_[ch][static_cast<std::size_t>(v)] =
                static_cast<std::uint8_t>(std::clamp(std::lround(out), 0L, 255L));
        }
    }
}

bool Runtime::applyPresetParameters(std::size_t index, const ParameterMap& values) {
    {
        std::lock_guard<std::mutex> guard(engine_mutex_);
        if (index >= engine_.presetCount()) {
            return false;
        }
        preset_parameters_.resize(engine_.presetCount());
        for (const auto& [key, value] : values) {
            preset_parameters_[index][key] = value;
        }
        beginTransitionLocked();
        engine_.presetAt(index).configure(preset_parameters_[index]);
    }
    wake();
    return true;
}

void Runtime::refreshRender() {
    wake();
}

bool Runtime::deviceSectionMatches(const KeyboardModel& current, const KeyboardModel& fresh) {
    return current.vendorId() == fresh.vendorId() && current.productId() == fresh.productId() &&
           current.keyCount() == fresh.keyCount() && current.packetLength() == fresh.packetLength();
}

void Runtime::setConfigObserver(std::function<void(const HyprConfig&)> observer) {
    std::lock_guard<std::mutex> guard(reload_mutex_);
    config_observer_ = std::move(observer);
}

std::string Runtime::reload() {
    // Serialised so the file watcher and a `reload` command cannot overlap.
    std::lock_guard<std::mutex> reload_guard(reload_mutex_);

    // RuntimeConfig has no default state (KeyboardModel needs a layout), so it
    // is built inside the optional.
    std::optional<RuntimeConfig> loaded;
    try {
        loaded.emplace(loader_.loadFromFile(config_path_));
    } catch (const std::exception& ex) {
        // A syntax error in a half-saved file must not take the lighting down.
        return std::string("Reload failed, keeping the running config: ") + ex.what();
    }
    RuntimeConfig& fresh = *loaded;

    if (!deviceSectionMatches(model_, fresh.model)) {
        // A different keyboard, layout or packet size needs a new handle, which
        // is more than an in-place swap can do. Ask main for a full restart.
        config_changed_.store(true);
        loop_cv_.notify_all();
        return "The [device] section changed; restarting to reopen the device.";
    }

    // The window source and the shortcut overlay's evdev reader are built at
    // startup from [hypr]; an in-place swap can retune them but not create
    // or replace them. Restart when the change needs that.
    {
        const auto watchers = [](const std::optional<HyprConfig>& h) {
            return h ? std::make_tuple(h->enabled, h->window_source, h->events_socket,
                                       h->shortcuts_overlay_preset_index >= 0)
                     : std::make_tuple(false, std::string{}, std::string{}, false);
        };
        bool same = false;
        {
            std::lock_guard<std::mutex> guard(engine_mutex_);
            same = watchers(hypr_) == watchers(fresh.hypr);
        }
        if (!same) {
            config_changed_.store(true);
            loop_cv_.notify_all();
            return "Window switching or the shortcut overlay changed; restarting to apply it.";
        }
    }

    std::string profile_to_apply;
    std::size_t layer_count = 0;
    std::optional<HyprConfig> observed;

    {
        std::lock_guard<std::mutex> guard(engine_mutex_);

        // Whatever changed -- a saved edit, a new wallpaper -- glide to it.
        beginTransitionLocked();
        theme_source_ = fresh.theme_source;
        theme_used_ = fresh.theme_used;
        theme_colors_ = fresh.theme_colors;
        theme_ = fresh.theme;

        engine_.setPresets(std::move(fresh.presets), std::move(fresh.preset_masks));
        engine_.setLayerStyles(std::move(fresh.preset_styles));
        // setPresets rebuilds the preset list, so the shared providers have to
        // be handed to the new instances.
        engine_.setKeyActivityProvider(key_activity_);
        engine_.setSystemState(system_state_);
        engine_.setChromaState(chroma_state_);
        // The server is already bound, so listen/port/timeout stay as they
        // were; the mode and the built-in layer's index follow the new file.
        chroma_config_.mode = fresh.chroma.mode;
        chroma_config_.preset_index = fresh.chroma.preset_index;
        chroma_state_->setEnabled(chroma_config_.mode != "off");
        for (std::size_t i = 0; i < fresh.preset_enabled.size(); ++i) {
            engine_.setPresetEnabled(i, fresh.preset_enabled[i]);
        }

        preset_parameters_ = std::move(fresh.preset_parameters);
        config_warnings_ = std::move(fresh.warnings);
        hypr_ = std::move(fresh.hypr);
        brightness_.store(std::clamp(fresh.brightness, 0, 100));
        frame_interval_ms_.store(std::max(1, static_cast<int>(fresh.frame_interval.count())));
        reactive_frame_interval_ms_.store(fresh.reactive_frame_interval_ms);
        min_send_interval_ms_.store(fresh.min_send_interval_ms);
        transition_ms_.store(fresh.transition_ms);
        setLedCorrectionLocked(fresh.color_balance, fresh.gamma);
        applyIndicatorsLocked(fresh.indicators, fresh.night);

        // Preset indices are rebuilt from scratch, so any override or cached
        // composition pointing at the old ones has to go.
        game_override_active_ = false;
        overlay_active_ = false;
        chroma_override_active_ = false;  // The next frame re-engages it.
        temporary_profile_active_ = false;
        revert_profile_.clear();
        active_game_.clear();
        saved_state_valid_ = false;
        saved_draw_list_.clear();
        saved_masks_.clear();
        current_draw_list_.clear();
        current_masks_.clear();

        // Stay on the same profile across a reload when it still exists.
        profile_to_apply = active_profile_;
        active_profile_.clear();
        if (hypr_) {
            if (profile_to_apply.empty() ||
                hypr_->profile_draw_order.find(profile_to_apply) == hypr_->profile_draw_order.end()) {
                profile_to_apply = hypr_->default_profile;
            }
            observed = hypr_;
        }
        if (!profile_to_apply.empty()) {
            applyProfileLocked(profile_to_apply);
        }
        layer_count = current_draw_list_.size();
    }

    if (observed && config_observer_) {
        config_observer_(*observed);
    }

    wake();

    std::ostringstream out;
    out << "Reloaded " << config_path_;
    if (!profile_to_apply.empty()) {
        out << "; profile " << profile_to_apply << " (" << layer_count << " layers)";
    }
    return out.str();
}

// --- Commands --------------------------------------------------------------

std::string Runtime::execute(const std::string& line) {
    const auto [cmd, args] = splitCommand(line);
    if (cmd.empty()) {
        return {};
    }

    if (cmd == "help") {
        return "Commands:\n"
               "  help                      show this help\n"
               "  status                    daemon and device state\n"
               "  list                      list presets\n"
               "  profiles                  list configured profiles\n"
               "  profile <name> [for <t>]  activate a profile, optionally for 30s/5m/1h\n"
               "  toggle <index>            toggle a preset on/off\n"
               "  set <index> <key> <value> set a preset parameter\n"
               "  frame <ms>                animation frame interval\n"
               "  brightness [0-100]        get or set master brightness\n"
               "  game list                 list configured games\n"
               "  game <name> <start|stop>  run a game, from those `game list` shows\n"
               "  pomodoro <start|pause|reset|skip|status>\n"
               "  chroma [auto|layer|off|status]  Chroma SDK game lighting\n"
               "  reload                    re-read the config file in place\n"
               "  metric <name> <0..1>      feed a value to a system_meter layer\n"
               "  state <name> <value>      set a status_light state (ok/warn/fail/busy/off)\n"
               "  watch <on|off>            watch the config file for changes\n"
               "  theme                     the wallpaper colours and where they came from\n"
               "  palette <effect|layer> [harmony] [seed]\n"
               "                            a palette from the wallpaper; with a layer index it\n"
               "                            is applied live. Harmonies: wallpaper analogous\n"
               "                            complementary split triad mono random (default)\n"
               "  ui                        the configurator's address (sinoctl ui opens it)\n"
               "  quit                      shut the daemon down";
    }
    if (cmd == "status") {
        return describeStatus();
    }
    if (cmd == "list") {
        return describePresets();
    }
    if (cmd == "profiles") {
        return describeProfiles();
    }
    if (cmd == "profile") {
        return cmdProfile(args);
    }
    if (cmd == "toggle") {
        return cmdToggle(args);
    }
    if (cmd == "set") {
        return cmdSet(args);
    }
    if (cmd == "frame") {
        return cmdFrame(args);
    }
    if (cmd == "brightness") {
        return cmdBrightness(args);
    }
    if (cmd == "reload") {
        return cmdReload();
    }
    if (cmd == "metric") {
        return cmdMetric(args);
    }
    if (cmd == "state") {
        return cmdState(args);
    }
    if (cmd == "game") {
        return cmdGame(args);
    }
    if (cmd == "complete") {
        return cmdComplete(args);
    }
    if (cmd == "pomodoro") {
        return cmdPomodoro(args);
    }
    if (cmd == "chroma") {
        return cmdChroma(args);
    }
    if (cmd == "snake") {
        // Kept as an alias; `game snake start` is the general form.
        return cmdGame("snake " + (args.empty() ? std::string("start") : args));
    }
    if (cmd == "watch") {
        return cmdWatch(args);
    }
    if (cmd == "theme") {
        return themeCommand(args);
    }
    if (cmd == "palette") {
        return paletteCommand(args);
    }
    if (cmd == "ui") {
        return cmdUi();
    }
    if (cmd == "quit" || cmd == "exit") {
        requestQuit();
        return "Shutting down.";
    }
    return "Unknown command '" + cmd + "'. Try 'help'.";
}

std::string Runtime::describeStatus() {
    std::ostringstream out;
    std::lock_guard<std::mutex> guard(engine_mutex_);
    out << "device:    " << model_.name() << " (" << std::hex << model_.vendorId() << ':'
        << model_.productId() << std::dec << ")\n";
    out << "transport: " << transport_->id()
        << (transport_->isConnected() ? " (connected)" : " (disconnected, retrying)") << '\n';
    out << "keys:      " << model_.keyCount() << '\n';
    out << "presets:   " << engine_.presetCount() << '\n';
    out << "profile:   " << (active_profile_.empty() ? "(none)" : active_profile_) << '\n';
    out << "layers:    " << current_draw_list_.size() << '\n';
    out << "animated:  " << (engine_.hasAnimatedEnabled() ? "yes" : "no") << '\n';
    out << "interval:  " << frame_interval_ms_.load() << " ms\n";
    out << "brightness: " << brightness_.load() << "%\n";
    out << "night:     " << night_.describe(std::time(nullptr)) << '\n';
    out << "caps lock: " << (key_activity_->capsLock() ? "on" : "off") << '\n';
    if (temporary_profile_active_) {
        const auto left = std::chrono::duration_cast<std::chrono::seconds>(
                              temporary_profile_expiry_ - BootClock::now())
                              .count();
        out << "hold:      " << std::max<long long>(0, left) << "s, then "
            << (revert_profile_.empty() ? "default" : revert_profile_) << '\n';
    }
    if (!active_game_.empty()) {
        out << "game:      " << active_game_ << '\n';
    }
    if (chroma_override_active_) {
        const auto chroma = chroma_state_->status();
        out << "chroma:    showing " << (chroma.app.empty() ? std::string("an app") : chroma.app) << '\n';
    }
    out << "watching:  " << (config_watch_enabled_.load() ? config_path_ : std::string("off"));
    return out.str();
}

std::string Runtime::describePresets() {
    std::ostringstream out;
    std::lock_guard<std::mutex> guard(engine_mutex_);
    const auto count = engine_.presetCount();
    out << "Presets (" << count << "):";
    for (std::size_t i = 0; i < count; ++i) {
        const auto& preset = engine_.presetAt(i);
        const bool drawn = std::find(current_draw_list_.begin(), current_draw_list_.end(), i) !=
                           current_draw_list_.end();
        out << "\n  [" << i << "] " << preset.id();
        out << (drawn ? " (drawn" : " (idle");
        if (preset.isAnimated()) {
            out << ", animated";
        }
        out << ')';
    }
    return out.str();
}

std::string Runtime::describeProfiles() {
    std::lock_guard<std::mutex> guard(engine_mutex_);
    if (!hypr_ || hypr_->profile_draw_order.empty()) {
        return "No profiles configured.";
    }
    std::vector<std::pair<std::string, std::size_t>> profiles;
    profiles.reserve(hypr_->profile_draw_order.size());
    for (const auto& [name, order] : hypr_->profile_draw_order) {
        profiles.emplace_back(name, order.size());
    }
    std::sort(profiles.begin(), profiles.end());

    std::ostringstream out;
    out << "Profiles (" << profiles.size() << "):";
    for (const auto& [name, layers] : profiles) {
        out << "\n  " << name << "  (" << layers << " layers)";
        if (name == active_profile_) {
            out << "  <- active";
        }
    }
    return out.str();
}

std::string Runtime::cmdProfile(const std::string& args) {
    if (args.empty()) {
        return "Usage: profile <name> [for <duration>]";
    }

    // profile <name> [for|--for|-f] <30s|5m|1h|seconds>
    const auto [name, rest] = splitCommand(args);
    std::chrono::seconds hold{0};
    if (!rest.empty()) {
        const auto [keyword, duration_text] = splitCommand(rest);
        if (keyword != "for" && keyword != "--for" && keyword != "-f") {
            return "Usage: profile <name> [for <duration>]";
        }
        if (!parseDuration(duration_text, hold)) {
            return "Invalid duration '" + duration_text + "'; try 30s, 5m or 1h";
        }
    }

    bool applied = false;
    {
        std::lock_guard<std::mutex> guard(engine_mutex_);
        // Remember where to go back to before the hold overwrites it.
        const std::string previous = temporary_profile_active_ ? revert_profile_ : active_profile_;
        applied = applyProfileLocked(name, true);
        if (applied) {
            profile_reason_ = hold.count() > 0 ? "it was chosen for a while" : "it was chosen by hand";
            if (hold.count() > 0) {
                temporary_profile_active_ = true;
                revert_profile_ = previous;
                temporary_profile_expiry_ = BootClock::now() + hold;
            } else {
                temporary_profile_active_ = false;
                revert_profile_.clear();
            }
        }
    }
    if (!applied) {
        return "No such profile: " + name;
    }
    wake();
    if (hold.count() > 0) {
        return "Activated profile " + name + " for " + std::to_string(hold.count()) + "s";
    }
    return "Activated profile " + name;
}

void Runtime::expireTemporaryProfileIfDue() {
    std::string revert_to;
    {
        std::lock_guard<std::mutex> guard(engine_mutex_);
        if (!temporary_profile_active_ ||
            BootClock::now() < temporary_profile_expiry_) {
            return;
        }
        temporary_profile_active_ = false;
        revert_to = revert_profile_;
        revert_profile_.clear();

        if (!revert_to.empty()) {
            applyProfileLocked(revert_to, true);
        } else if (hypr_ && !hypr_->default_profile.empty()) {
            applyProfileLocked(hypr_->default_profile, true);
        }
    }
    wake();
}

std::string Runtime::cmdToggle(const std::string& arg) {
    std::size_t index = 0;
    if (!parseIndex(arg, index)) {
        return "Usage: toggle <index>";
    }
    bool enabled = false;
    {
        std::lock_guard<std::mutex> guard(engine_mutex_);
        if (index >= engine_.presetCount()) {
            return "Invalid preset index " + arg;
        }
        enabled = !engine_.presetEnabled(index);
        engine_.setPresetEnabled(index, enabled);

        // Toggling by hand means the user is driving the stack manually, so
        // step out of the profile's draw list and honour the enabled flags.
        current_draw_list_.clear();
        engine_.setDrawList({});
        active_profile_.clear();
    }
    wake();
    return "Preset " + arg + (enabled ? " on" : " off");
}

std::string Runtime::cmdSet(const std::string& args) {
    const auto [index_text, rest] = splitCommand(args);
    const auto [key, value] = splitCommand(rest);
    std::size_t index = 0;
    if (!parseIndex(index_text, index) || key.empty() || value.empty()) {
        return "Usage: set <index> <key> <value>";
    }
    {
        std::lock_guard<std::mutex> guard(engine_mutex_);
        if (index >= engine_.presetCount()) {
            return "Invalid preset index " + index_text;
        }
        preset_parameters_.resize(engine_.presetCount());
        preset_parameters_[index][key] = value;
        try {
            engine_.presetAt(index).configure(preset_parameters_[index]);
        } catch (const std::exception& ex) {
            return std::string("Rejected: ") + ex.what();
        }
    }
    wake();
    return "Set preset " + index_text + ' ' + key + " = " + value;
}

std::string Runtime::cmdFrame(const std::string& arg) {
    std::size_t interval = 0;
    if (!parseIndex(arg, interval) || interval == 0) {
        return "Usage: frame <milliseconds>";
    }
    frame_interval_ms_.store(static_cast<int>(interval));
    wake();
    return "Frame interval set to " + arg + " ms";
}

std::string Runtime::cmdMetric(const std::string& args) {
    const auto [name, value_text] = splitCommand(args);
    if (name.empty() || value_text.empty()) {
        return "Usage: metric <name> <0..1>";
    }
    double value = 0.0;
    try {
        std::size_t consumed = 0;
        value = std::stod(value_text, &consumed);
        if (consumed != value_text.size()) {
            return "Invalid value '" + value_text + "'; expected a number from 0 to 1";
        }
    } catch (...) {
        return "Invalid value '" + value_text + "'; expected a number from 0 to 1";
    }
    system_state_->setMetric(name, value);
    wake();
    return "Metric " + name + " = " + value_text;
}

std::string Runtime::cmdState(const std::string& args) {
    const auto [name, value] = splitCommand(args);
    if (name.empty() || value.empty()) {
        return "Usage: state <name> <ok|warn|fail|busy|off>";
    }
    system_state_->setState(name, value);
    wake();
    return "State " + name + " = " + value;
}

std::string Runtime::cmdReload() {
    return reload();
}

std::string Runtime::cmdBrightness(const std::string& arg) {
    if (arg.empty()) {
        return "Brightness is " + std::to_string(brightness_.load()) + "%";
    }
    std::size_t value = 0;
    if (!parseIndex(arg, value) || value > 100) {
        return "Usage: brightness <0-100>";
    }
    brightness_.store(static_cast<int>(value));
    wake();
    return "Brightness set to " + std::to_string(value) + "%";
}

// Bare newline-separated names for shell completion. Deliberately not
// pretty-printed: completion scripts consume this directly.
std::string Runtime::cmdComplete(const std::string& args) {
    const auto [what, ignored] = splitCommand(args);
    (void)ignored;

    std::ostringstream out;

    if (what == "profiles") {
        std::lock_guard<std::mutex> guard(engine_mutex_);
        if (!hypr_) {
            return {};
        }
        std::vector<std::string> names;
        names.reserve(hypr_->profile_draw_order.size());
        for (const auto& [name, order] : hypr_->profile_draw_order) {
            names.push_back(name);
        }
        std::sort(names.begin(), names.end());
        for (const auto& name : names) {
            out << name << '\n';
        }
        return out.str();
    }

    if (what == "games") {
        std::lock_guard<std::mutex> guard(engine_mutex_);
        std::vector<std::string> names;
        for (std::size_t i = 0; i < engine_.presetCount(); ++i) {
            if (auto* game = dynamic_cast<GamePreset*>(&engine_.presetAt(i))) {
                names.push_back(game->gameName());
            }
        }
        std::sort(names.begin(), names.end());
        for (const auto& name : names) {
            out << name << '\n';
        }
        return out.str();
    }

    if (what == "commands" || what.empty()) {
        static const char* kCommands[] = {
            "help",  "status", "list",   "profiles", "profile", "brightness", "frame",
            "set",   "toggle", "game",   "metric",   "state",   "reload",     "watch",
            "quit",  "complete", "pomodoro", "chroma", "ui", "theme", "palette",
        };
        for (const char* command : kCommands) {
            out << command << '\n';
        }
        return out.str();
    }

    return "Usage: complete <commands|profiles|games>";
}

// A timer needs commands, not just config, so it gets its own verb rather
// than being driven through `set`.
std::string Runtime::cmdPomodoro(const std::string& args) {
    const auto [action, ignored] = splitCommand(args);
    (void)ignored;

    std::lock_guard<std::mutex> guard(engine_mutex_);

    PomodoroPreset* timer = nullptr;
    for (std::size_t i = 0; i < engine_.presetCount(); ++i) {
        if (auto* candidate = dynamic_cast<PomodoroPreset*>(&engine_.presetAt(i))) {
            timer = candidate;
            break;
        }
    }
    if (timer == nullptr) {
        return "No pomodoro preset configured. Add a profile layer with type = \"pomodoro\".";
    }

    if (action.empty() || action == "status") {
        return timer->statusLine();
    }
    if (action == "start" || action == "resume") {
        timer->start();
    } else if (action == "pause" || action == "stop") {
        timer->pause();
    } else if (action == "reset") {
        timer->reset();
    } else if (action == "skip" || action == "next") {
        timer->skip();
    } else {
        return "Usage: pomodoro <start|pause|reset|skip|status>";
    }

    dirty_.store(true);
    loop_cv_.notify_all();
    return timer->statusLine();
}

std::string Runtime::listGames() {
    std::lock_guard<std::mutex> guard(engine_mutex_);
    std::vector<std::string> names;
    for (std::size_t i = 0; i < engine_.presetCount(); ++i) {
        if (auto* game = dynamic_cast<GamePreset*>(&engine_.presetAt(i))) {
            names.push_back(game->gameName() + (game->isGameRunning() ? "  <- running" : ""));
        }
    }
    if (names.empty()) {
        return "No games configured. Add a profile layer with type = \"snake\", \"tetris\", "
               "\"pong\" or \"life\".";
    }
    std::sort(names.begin(), names.end());

    std::ostringstream out;
    out << "Games:";
    for (const auto& name : names) {
        out << "\n  " << name;
    }
    return out.str();
}

std::string Runtime::cmdGame(const std::string& args) {
    const auto [first, second] = splitCommand(args);

    if (first.empty() || first == "list") {
        return listGames();
    }

    // `game stop` with no name stops whatever is running.
    const bool stop_anything = (first == "stop" && second.empty());
    const std::string name = stop_anything ? std::string{} : first;
    const std::string action = stop_anything ? std::string("stop")
                                             : (second.empty() ? std::string("start") : second);

    if (action != "start" && action != "stop") {
        return "Usage: game <name> <start|stop>, game stop, or game list";
    }

    std::string reply;
    {
        std::lock_guard<std::mutex> guard(engine_mutex_);

        GamePreset* target = nullptr;
        std::size_t target_index = 0;
        for (std::size_t i = 0; i < engine_.presetCount(); ++i) {
            auto* game = dynamic_cast<GamePreset*>(&engine_.presetAt(i));
            if (game == nullptr) {
                continue;
            }
            if (stop_anything ? game->isGameRunning() : game->gameName() == name) {
                target = game;
                target_index = i;
                break;
            }
        }

        if (target == nullptr) {
            if (stop_anything) {
                return "No game is running.";
            }
            return "No '" + name + "' preset configured. Add a profile layer with type = \"" + name +
                   "\".";
        }

        if (action == "start") {
            // Only one game at a time: the display is exclusive.
            for (std::size_t i = 0; i < engine_.presetCount(); ++i) {
                auto* other = dynamic_cast<GamePreset*>(&engine_.presetAt(i));
                if (other != nullptr && other != target && other->isGameRunning()) {
                    other->stopGame();
                    engine_.setPresetEnabled(i, false);
                }
            }
            // If a modifier is being held, reveal the base first so the game
            // saves the real profile, not the overlay, as what to restore.
            overlayDisengageLocked();
            clearChromaOverrideLocked();
            target->startGame(model_);
            engine_.setPresetEnabled(target_index, true);
            applyGameOverrideLocked(target_index);
            active_game_ = target->gameName();
            reply = "Started " + target->gameName() + ".";
        } else {
            target->stopGame();
            engine_.setPresetEnabled(target_index, false);
            clearGameOverrideLocked();
            reply = "Stopped " + target->gameName() + ".";
            active_game_.clear();
        }
    }
    wake();
    return reply;
}

void Runtime::applyGameOverrideLocked(std::size_t game_index) {
    if (!game_override_active_) {
        saved_draw_list_ = current_draw_list_;
        saved_masks_ = current_masks_;
        saved_state_valid_ = true;
        game_override_active_ = true;
    }

    const std::vector<std::size_t> only = {game_index};
    engine_.setDrawList(only);
    current_draw_list_ = only;
    engine_.setPresetMask(game_index, std::vector<bool>(model_.keyCount(), true));
}

void Runtime::clearGameOverrideLocked() {
    if (!game_override_active_) {
        return;
    }
    game_override_active_ = false;

    if (saved_state_valid_) {
        if (saved_masks_.size() == engine_.presetCount()) {
            engine_.setPresetMasks(saved_masks_, true);
            current_masks_ = saved_masks_;
        }
        engine_.setDrawList(saved_draw_list_);
        current_draw_list_ = saved_draw_list_;
    }

    saved_state_valid_ = false;
    saved_draw_list_.clear();
    saved_masks_.clear();
}

// --- Shortcut overlay -------------------------------------------------------

bool Runtime::overlayEngage(std::size_t preset_index) {
    {
        std::lock_guard<std::mutex> guard(engine_mutex_);
        if (preset_index >= engine_.presetCount() || game_override_active_ ||
            chroma_override_active_) {
            return false;  // no overlay over a running game, ours or a Chroma one
        }
        if (!overlay_active_) {
            // Save the profile currently showing; it is what disengage reveals,
            // kept current by the window watchers writing to the saved slot.
            saved_draw_list_ = current_draw_list_;
            saved_masks_ = current_masks_;
            saved_state_valid_ = true;
            overlay_active_ = true;
        }
        const std::vector<std::size_t> only = {preset_index};
        engine_.setDrawList(only);
        current_draw_list_ = only;
    }
    wake();
    return true;
}

void Runtime::overlayUpdateMask(std::size_t preset_index, const std::vector<bool>& mask) {
    {
        std::lock_guard<std::mutex> guard(engine_mutex_);
        if (!overlay_active_ || preset_index >= engine_.presetCount()) {
            return;
        }
        // The overlay's own mask is shown live; only base-profile changes are
        // routed to the saved slot.
        engine_.setPresetMask(preset_index, mask);
    }
    wake();
}

void Runtime::overlayDisengageLocked() {
    if (!overlay_active_) {
        return;
    }
    overlay_active_ = false;

    if (saved_state_valid_) {
        if (saved_masks_.size() == engine_.presetCount()) {
            engine_.setPresetMasks(saved_masks_, true);
            current_masks_ = saved_masks_;
        }
        engine_.setDrawList(saved_draw_list_);
        current_draw_list_ = saved_draw_list_;
    }

    saved_state_valid_ = false;
    saved_draw_list_.clear();
    saved_masks_.clear();
}

void Runtime::overlayDisengage() {
    {
        std::lock_guard<std::mutex> guard(engine_mutex_);
        overlayDisengageLocked();
    }
    wake();
}

// --- Chroma SDK apps ---------------------------------------------------------

ChromaConfig Runtime::chromaConfig() const {
    std::lock_guard<std::mutex> guard(engine_mutex_);
    return chroma_config_;
}

bool Runtime::chromaLayerInBaseLocked() const {
    const auto& base = (baseOverriddenLocked() && saved_state_valid_) ? saved_draw_list_
                                                                      : current_draw_list_;
    for (std::size_t index : base) {
        if (static_cast<int>(index) != chroma_config_.preset_index &&
            index < engine_.presetCount() && engine_.presetAt(index).id() == "chroma") {
            return true;
        }
    }
    return false;
}

void Runtime::applyChromaOverrideLocked() {
    const auto index = static_cast<std::size_t>(chroma_config_.preset_index);
    if (!chroma_override_active_) {
        saved_draw_list_ = current_draw_list_;
        saved_masks_ = current_masks_;
        saved_state_valid_ = true;
        chroma_override_active_ = true;
    }
    const std::vector<std::size_t> only = {index};
    engine_.setDrawList(only);
    current_draw_list_ = only;
    engine_.setPresetMask(index, std::vector<bool>(model_.keyCount(), true));
}

void Runtime::clearChromaOverrideLocked() {
    if (!chroma_override_active_) {
        return;
    }
    chroma_override_active_ = false;

    if (saved_state_valid_) {
        if (saved_masks_.size() == engine_.presetCount()) {
            engine_.setPresetMasks(saved_masks_, true);
            current_masks_ = saved_masks_;
        }
        engine_.setDrawList(saved_draw_list_);
        current_draw_list_ = saved_draw_list_;
    }

    saved_state_valid_ = false;
    saved_draw_list_.clear();
    saved_masks_.clear();
}

void Runtime::maybeEngageChromaLocked() {
    if (chroma_config_.mode != "auto" || chroma_override_active_ || game_override_active_) {
        return;
    }
    const int index = chroma_config_.preset_index;
    if (index < 0 || static_cast<std::size_t>(index) >= engine_.presetCount()) {
        return;
    }
    if (chromaLayerInBaseLocked()) {
        return;  // The profile places the frames itself; leave it be.
    }
    // If a modifier is held, reveal the base first so the takeover saves the
    // real profile, not the shortcut overlay, as what to restore.
    overlayDisengageLocked();
    applyChromaOverrideLocked();
}

void Runtime::chromaFrame() {
    {
        std::lock_guard<std::mutex> guard(engine_mutex_);
        maybeEngageChromaLocked();
    }
    wake();
}

void Runtime::chromaIdle() {
    {
        std::lock_guard<std::mutex> guard(engine_mutex_);
        clearChromaOverrideLocked();
    }
    wake();
}

std::string Runtime::describeChroma() {
    const auto status = chroma_state_->status();
    std::lock_guard<std::mutex> guard(engine_mutex_);
    std::ostringstream out;
    out << "mode:      " << chroma_config_.mode << '\n';
    if (status.listening) {
        out << "listening: 127.0.0.1:" << status.port << '\n';
    } else if (!status.listen_error.empty()) {
        out << "listening: no -- " << status.listen_error << '\n';
    } else {
        out << "listening: no (disabled in [chroma] or with --no-chroma)\n";
    }
    out << "sessions:  " << status.sessions << '\n';
    if (status.frames > 0) {
        const auto ago = std::chrono::duration<double>(std::chrono::steady_clock::now() -
                                                       status.last_frame)
                             .count();
        std::ostringstream age;
        age.setf(std::ios::fixed);
        age.precision(1);
        age << ago;
        out << "last app:  " << status.app << " (" << status.frames << " frames, last " << age.str()
            << "s ago)\n";
    }
    if (chroma_override_active_) {
        out << "showing:   yes, over the active profile";
    } else if (game_override_active_) {
        out << "showing:   no -- a game owns the keyboard";
    } else if (chromaLayerInBaseLocked()) {
        out << "showing:   in the active profile's chroma layer";
    } else {
        out << "showing:   no";
    }
    return out.str();
}

// No polling to switch on or off: frames are pushed in by the server as they
// arrive. These only decide what happens to them.
std::string Runtime::cmdChroma(const std::string& args) {
    const auto [action, ignored] = splitCommand(args);
    (void)ignored;

    if (action.empty() || action == "status") {
        return describeChroma();
    }

    std::string reply;
    {
        std::lock_guard<std::mutex> guard(engine_mutex_);
        if (action == "auto" || action == "on") {
            chroma_config_.mode = "auto";
            chroma_state_->setEnabled(true);
            // An app may already be mid-stream; show it now, not on its next frame.
            ChromaState::Grid probe{};
            if (chroma_state_->grid(probe) != 0) {
                maybeEngageChromaLocked();
            }
            reply = "Chroma: auto -- apps sending frames take the keyboard over.";
        } else if (action == "layer") {
            chroma_config_.mode = "layer";
            chroma_state_->setEnabled(true);
            clearChromaOverrideLocked();
            reply = "Chroma: layer -- frames show only in profiles with a chroma layer.";
        } else if (action == "off") {
            chroma_config_.mode = "off";
            chroma_state_->setEnabled(false);
            clearChromaOverrideLocked();
            reply = "Chroma: off -- apps keep running, but nothing is shown.";
        } else {
            return "Usage: chroma [auto|layer|off|status]";
        }
    }
    wake();
    return reply;
}

// --- Config watching -------------------------------------------------------

std::string Runtime::cmdWatch(const std::string& arg) {
    if (arg == "on") {
        if (config_watch_enabled_.load()) {
            return "Config watch already on.";
        }
        startConfigWatch();
        return "Watching " + config_path_ + " for changes.";
    }
    if (arg == "off") {
        if (!config_watch_enabled_.load()) {
            return "Config watch already off.";
        }
        stopConfigWatch();
        return "Config watch off.";
    }
    return "Usage: watch <on|off>";
}

void Runtime::startConfigWatch() {
    if (config_watch_enabled_.exchange(true)) {
        return;
    }
    config_changed_.store(false);
    config_watch_thread_ = std::thread([this]() {
        ConfigWatcher watcher(config_path_);
        // profiles.d is part of the config too: the configurator saves there,
        // and people drop files in by hand.
        auto profiles_signature = [this]() {
            std::string sig;
            for (const auto& file : configmodel::profileFiles(config_path_)) {
                sig += file.name;
                sig += '\0';
                sig += std::to_string(std::hash<std::string>{}(file.text));
                sig += '\n';
            }
            return sig;
        };
        std::string last_profiles = profiles_signature();
        while (config_watch_enabled_.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            if (!config_watch_enabled_.load()) {
                break;
            }
            const std::string profiles_now = profiles_signature();
            const bool profiles_changed = profiles_now != last_profiles;
            last_profiles = profiles_now;
            if (profiles_changed) {
                std::cout << "[ConfigWatcher] profiles.d changed.\n";
            }
            if (watcher.hasChanged() || profiles_changed) {
                // Reload in place and keep watching, rather than tearing the
                // whole runtime down and reopening the device.
                std::cout << '\n' << reload() << '\n' << std::flush;
                if (config_changed_.load()) {
                    break;  // device section changed; main will restart us
                }
            }
        }
    });
}

void Runtime::stopConfigWatch() {
    if (!config_watch_enabled_.exchange(false)) {
        return;
    }
    if (config_watch_thread_.joinable()) {
        config_watch_thread_.join();
    }
}

// --- Configurator support ------------------------------------------------

std::vector<Runtime::SeenWindow> Runtime::recentWindows() const {
    std::lock_guard<std::mutex> guard(engine_mutex_);
    std::vector<SeenWindow> out;
    out.reserve(seen_windows_.size());
    for (const auto& [_, w] : seen_windows_) {
        out.push_back(w);
    }
    std::sort(out.begin(), out.end(),
              [](const SeenWindow& a, const SeenWindow& b) { return a.last_seen > b.last_seen; });
    return out;
}

std::string Runtime::transportId() const {
    return transport_->id();
}

bool Runtime::deviceConnected() const {
    return transport_->isConnected();
}

std::vector<std::string> Runtime::configWarnings() const {
    std::lock_guard<std::mutex> guard(engine_mutex_);
    return config_warnings_;
}

void Runtime::setUiUrl(std::string url) {
    std::lock_guard<std::mutex> guard(engine_mutex_);
    ui_url_ = std::move(url);
}

std::string Runtime::cmdUi() {
    std::lock_guard<std::mutex> guard(engine_mutex_);
    if (ui_url_.empty()) {
        return "The configurator is not running (disabled with [ui] enabled = false, or its port "
               "could not be bound; see the daemon log).";
    }
    return ui_url_;
}

std::uint64_t Runtime::latestFrame(std::vector<RgbColor>& out) const {
    std::lock_guard<std::mutex> guard(engine_mutex_);
    out = last_frame_;
    return frame_seq_.load();
}

std::string Runtime::setLiveProfile(const std::string& name, const json::Value& layers,
                                    const json::Value& zones) {
    using configmodel::paramsToMap;
    // Build outside the lock: constructing a simulation can take a moment.
    const auto& list = layers.array();
    bool same_shape = false;
    const auto current_theme = theme();
    std::vector<ParameterMap> new_params;
    new_params.reserve(list.size());
    for (const auto& l : list) {
        ParameterMap params = paramsToMap(l["params"]);
        configmodel::applyTheme(l["type"].str("static_color"), params, *current_theme);
        new_params.push_back(std::move(params));
    }
    {
        std::lock_guard<std::mutex> guard(engine_mutex_);
        if (live_engine_ && live_profile_ == name && live_layers_.array().size() == list.size()) {
            same_shape = true;
            const auto& old = live_layers_.array();
            for (std::size_t i = 0; i < list.size(); ++i) {
                if (old[i]["type"] != list[i]["type"]) {
                    same_shape = false;
                    break;
                }
            }
        }
        if (same_shape) {
            // Settings, masks, styles and visibility only: retune in place.
            std::vector<std::size_t> draw;
            for (std::size_t i = 0; i < list.size(); ++i) {
                const ParameterMap& params = new_params[i];
                if (i < live_params_.size() && live_params_[i] != params) {
                    // A removed key means "back to default", which configure()
                    // cannot do on a live instance, so that layer is rebuilt.
                    bool removed = false;
                    for (const auto& [k, _] : live_params_[i]) {
                        if (params.find(k) == params.end()) {
                            removed = true;
                            break;
                        }
                    }
                    if (removed) {
                        same_shape = false;
                        break;
                    }
                    try {
                        live_engine_->presetAt(i).configure(params);
                    } catch (const std::exception& ex) {
                        return "layer " + std::to_string(i + 1) + ": " + ex.what();
                    }
                    live_params_[i] = params;
                }
                live_engine_->setPresetMask(i, configmodel::layerMask(list[i], zones, model_));
                LayerStyle style;
                style.opacity = std::clamp(list[i]["opacity"].asNumber(1.0), 0.0, 1.0);
                style.blend = parseBlendMode(list[i]["blend"].str("normal"));
                live_engine_->setLayerStyle(i, style);
                const bool on = list[i]["enabled"].asBool(true);
                live_engine_->setPresetEnabled(i, on);
                if (on) {
                    draw.push_back(i);
                }
            }
            if (same_shape) {
                live_engine_->setDrawList(draw);
                live_layers_ = layers;
            }
        }
    }
    if (same_shape) {
        wake();
        return {};
    }

    configmodel::LayerStack stack;
    try {
        stack = configmodel::buildStack(layers, zones, model_, loader_.registry(), current_theme.get());
    } catch (const std::exception& ex) {
        return ex.what();
    }
    auto engine = std::make_unique<EffectEngine>(model_, *transport_);
    const std::size_t count = stack.presets.size();
    engine->setPresets(std::move(stack.presets), std::move(stack.masks));
    engine->setLayerStyles(std::move(stack.styles));
    for (std::size_t i = 0; i < count; ++i) {
        engine->setPresetEnabled(i, false);
    }
    for (std::size_t i : stack.draw_list) {
        engine->setPresetEnabled(i, true);
    }
    engine->setDrawList(stack.draw_list);
    engine->setKeyActivityProvider(key_activity_);
    engine->setSystemState(system_state_);
    engine->setChromaState(chroma_state_);
    {
        std::lock_guard<std::mutex> guard(engine_mutex_);
        if (!live_engine_ || live_profile_ != name) {
            beginTransitionLocked();  // glide into the edit, not on every rebuild
        }
        live_engine_ = std::move(engine);
        live_profile_ = name;
        live_layers_ = layers;
        live_params_ = std::move(stack.params);
    }
    wake();
    return {};
}

void Runtime::clearLiveProfile() {
    {
        std::lock_guard<std::mutex> guard(engine_mutex_);
        if (!live_engine_) {
            return;
        }
        beginTransitionLocked();
        live_engine_.reset();
        live_profile_.clear();
        live_layers_ = json::Value();
        live_params_.clear();
    }
    wake();
}

json::Value Runtime::statusJson() const {
    using json::Value;
    const auto chroma = chroma_state_->status();
    std::lock_guard<std::mutex> guard(engine_mutex_);
    Value out;
    char hex[8];
    Value device;
    device["name"] = Value(model_.name());
    std::snprintf(hex, sizeof(hex), "%04x", model_.vendorId());
    device["vid"] = Value(std::string(hex));
    std::snprintf(hex, sizeof(hex), "%04x", model_.productId());
    device["pid"] = Value(std::string(hex));
    device["transport"] = Value(transport_->id());
    device["connected"] = Value(transport_->isConnected());
    device["keys"] = Value(model_.keyCount());
    out["device"] = device;

    out["profile"] = Value(active_profile_);
    out["profile_reason"] = Value(profile_reason_);
    out["live_profile"] = Value(live_engine_ ? live_profile_ : std::string{});
    Value window;
    window["class"] = Value(focused_class_);
    window["title"] = Value(focused_title_);
    out["window"] = window;
    out["brightness"] = Value(brightness_.load());
    out["fps"] = Value(1000 / std::max(1, frame_interval_ms_.load()));
    out["game"] = Value(active_game_);
    if (temporary_profile_active_) {
        Value hold;
        hold["seconds"] = Value(static_cast<double>(std::max<long long>(
            0, std::chrono::duration_cast<std::chrono::seconds>(temporary_profile_expiry_ - BootClock::now())
                   .count())));
        hold["then"] = Value(revert_profile_);
        out["hold"] = hold;
    }

    for (std::size_t i = 0; i < engine_.presetCount(); ++i) {
        if (const auto* timer = dynamic_cast<const PomodoroPreset*>(&engine_.presetAt(i))) {
            const auto st = timer->state();
            Value p;
            p["phase"] = Value(st.phase == PomodoroPreset::Phase::Work         ? "work"
                               : st.phase == PomodoroPreset::Phase::ShortBreak ? "short break"
                                                                              : "long break");
            p["remaining"] = Value(st.remaining);
            p["length"] = Value(st.length);
            p["running"] = Value(st.running);
            p["round"] = Value(st.round);
            p["rounds"] = Value(st.rounds);
            out["pomodoro"] = p;
            break;
        }
    }

    Value games{json::Array{}};
    for (std::size_t i = 0; i < engine_.presetCount(); ++i) {
        if (const auto* game = dynamic_cast<const GamePreset*>(&engine_.presetAt(i))) {
            const std::string name = game->gameName();
            bool dup = false;
            for (const auto& g : games.array()) {
                dup = dup || g.str() == name;
            }
            if (!dup) {
                games.push(Value(name));
            }
        }
    }
    out["games"] = games;

    Value ch;
    ch["mode"] = Value(chroma_config_.mode);
    ch["listening"] = Value(chroma.listening);
    ch["port"] = Value(chroma.port);
    ch["error"] = Value(chroma.listen_error);
    ch["sessions"] = Value(static_cast<double>(chroma.sessions));
    ch["app"] = Value(chroma.app);
    ch["showing"] = Value(chroma_override_active_);
    if (chroma.frames > 0) {
        ch["last_frame_ago"] = Value(
            std::chrono::duration<double>(std::chrono::steady_clock::now() - chroma.last_frame).count());
    }
    out["chroma"] = ch;

    out["config_path"] = Value(config_path_);
    out["profiles_dir"] = Value(configmodel::profilesDir(config_path_).string());
    out["watching_config"] = Value(config_watch_enabled_.load());
    out["warnings"] = Value(static_cast<double>(config_warnings_.size()));
    return out;
}

// --- Wallpaper colours ---------------------------------------------------

namespace {

// A coloured block for the terminal, so `theme` and `palette` show the
// colours rather than just name them.
std::string swatch(RgbColor c) {
    std::ostringstream out;
    out << "\x1b[48;2;" << int(c.r) << ';' << int(c.g) << ';' << int(c.b) << "m      \x1b[0m";
    return out.str();
}

std::string hexOf(RgbColor c) {
    char buf[8];
    std::snprintf(buf, sizeof(buf), "#%02x%02x%02x", c.r, c.g, c.b);
    return buf;
}

Theme loadThemeOrFallback(const std::string& source) {
    if (!source.empty()) {
        if (auto theme = Theme::fromFile(source, nullptr)) {
            return *theme;
        }
    }
    return Theme::fallback();
}

}  // namespace

std::shared_ptr<const Theme> Runtime::theme() const {
    std::lock_guard<std::mutex> guard(engine_mutex_);
    if (theme_) {
        return theme_;
    }
    return std::make_shared<Theme>(loadThemeOrFallback(theme_source_));
}

json::Value Runtime::themeJson() const {
    std::lock_guard<std::mutex> guard(engine_mutex_);
    json::Value out;
    out["source"] = json::Value(theme_source_);
    out["used"] = json::Value(theme_used_);
    json::Value colors{json::Array{}};
    for (const auto& [name, c] : theme_colors_) {
        json::Value entry;
        entry["name"] = json::Value(name);
        entry["hex"] = json::Value(hexOf(c));
        colors.push(entry);
    }
    out["colors"] = colors;
    json::Value harmonies{json::Array{}};
    for (const auto& h : Theme::harmonies()) harmonies.push(json::Value(h));
    out["harmonies"] = harmonies;
    // Where a colours file would be found, for the source field's hint.
    json::Value candidates{json::Array{}};
    std::string detected;
    for (const auto& path : Theme::candidatePaths()) {
        candidates.push(json::Value(path));
        std::error_code ec;
        if (detected.empty() && std::filesystem::exists(path, ec)) detected = path;
    }
    out["candidates"] = candidates;
    out["detected"] = json::Value(detected);
    return out;
}

std::string Runtime::themeCommand(const std::string& args) {
    (void)args;
    std::string source;
    bool used = false;
    std::vector<std::pair<std::string, RgbColor>> colors;
    {
        std::lock_guard<std::mutex> guard(engine_mutex_);
        source = theme_source_;
        used = theme_used_;
        colors = theme_colors_;
    }
    std::ostringstream out;
    out << "source:  " << (source.empty() ? "built-in fallback (no matugen or pywal file found)" : source)
        << '\n'
        << "in use:  " << (used ? "yes, following the wallpaper" : "no layer uses it yet") << '\n';
    for (const auto& [name, color] : colors) {
        out << "  @" << name << std::string(name.size() < 9 ? 9 - name.size() : 1, ' ')
            << swatch(color) << ' ' << hexOf(color) << '\n';
    }
    out << "Use @name in any colour setting, `theme = true` on a layer for a ready "
           "combination,\nor `palette <effect>` for more.";
    return out.str();
}

std::string Runtime::paletteCommand(const std::string& args) {
    std::istringstream in(args);
    std::string target, harmony = "random", seed_text;
    in >> target >> harmony >> seed_text;
    if (target.empty()) {
        return "Usage: palette <effect|layer index> [harmony] [seed]";
    }
    if (std::find(Theme::harmonies().begin(), Theme::harmonies().end(), harmony) ==
        Theme::harmonies().end()) {
        std::string list;
        for (const auto& h : Theme::harmonies()) list += ' ' + h;
        return "Unknown harmony '" + harmony + "'. One of:" + list;
    }

    // A layer index applies it live; an effect name just prints it.
    std::optional<std::size_t> layer;
    std::string effect = target;
    std::string source;
    {
        std::lock_guard<std::mutex> guard(engine_mutex_);
        source = theme_source_;
        if (!target.empty() && std::all_of(target.begin(), target.end(), ::isdigit)) {
            const auto index = static_cast<std::size_t>(std::stoul(target));
            if (index >= engine_.presetCount()) {
                return "No layer " + target + " (see `list`).";
            }
            layer = index;
            effect = engine_.presetAt(index).id();
        }
    }

    unsigned seed = 0;
    if (!seed_text.empty()) {
        try {
            seed = static_cast<unsigned>(std::stoul(seed_text));
        } catch (...) {
            return "The seed must be a number.";
        }
    } else {
        seed = static_cast<unsigned>(std::chrono::steady_clock::now().time_since_epoch().count());
        seed %= 100000u;
    }

    const Theme theme = loadThemeOrFallback(source).variation(harmony, seed);
    const ParameterMap palette = theme.palette(effect);
    if (palette.empty()) {
        return "'" + effect + "' has no colours a palette can set.";
    }

    std::ostringstream out;
    out << "# " << effect << ", " << harmony << " (seed " << seed
        << "; the same seed gives the same palette)\n";
    for (const auto& [key, value] : palette) {
        if (value.empty() || value.front() != '#') {
            out << key << " = " << value << '\n';  // a number such as tint_mix
            continue;
        }
        std::vector<std::string> items;
        std::istringstream list(value);
        for (std::string item; std::getline(list, item, ',');) items.push_back(item);
        out << key << " = ";
        if (items.size() > 1) out << '[';
        for (std::size_t i = 0; i < items.size(); ++i) {
            out << (i ? ", " : "") << '"' << items[i] << '"';
        }
        if (items.size() > 1) out << ']';
        out << "    #";
        for (const auto& item : items) out << ' ' << swatch(color::hex(item));
        out << '\n';
    }
    if (layer) {
        applyPresetParameters(*layer, palette);
        out << "Applied to layer " << *layer << " (not saved; `reload` puts it back).";
    }
    return out.str();
}

void Runtime::startThemeWatch() {
    if (theme_watch_enabled_.exchange(true)) {
        return;
    }
    theme_watch_thread_ = std::thread([this]() {
        namespace fs = std::filesystem;
        auto stamp = [](const std::string& path) {
            std::error_code ec;
            const auto t = fs::last_write_time(path, ec);
            return ec ? fs::file_time_type{} : t;
        };
        // Takes in a new wallpaper. Layers using the theme need the config
        // rebuilt (and crossfade to it); without any, only the colours that
        // palettes and Randomize start from change, so swap those in place.
        auto apply = [this](const std::string& path, const char* why) {
            bool used = false;
            {
                std::lock_guard<std::mutex> guard(engine_mutex_);
                used = theme_used_;
            }
            if (used) {
                std::cout << "[Theme] " << why << "; recolouring.\n";
                std::cout << reload() << '\n';
                return;
            }
            std::string error;
            auto fresh = Theme::fromFile(path, &error);
            if (!fresh) {
                std::cerr << "[Theme] " << error << "; keeping the previous colours.\n";
                return;
            }
            std::lock_guard<std::mutex> guard(engine_mutex_);
            theme_source_ = fresh->source();
            theme_colors_ = fresh->ledColors();
            theme_ = std::make_shared<const Theme>(std::move(*fresh));
            std::cout << "[Theme] " << why << "; palettes now start from it.\n";
        };

        std::string watched;
        fs::file_time_type seen{};
        int ticks = 0;
        while (theme_watch_enabled_.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
            if (++ticks < 4) continue;  // look once a second
            ticks = 0;

            std::string source;
            {
                std::lock_guard<std::mutex> guard(engine_mutex_);
                source = theme_source_;
            }
            if (source.empty()) {
                // On the built-in colours: pick up a theme file that appears
                // (matugen run for the first time, or installed later).
                for (const auto& candidate : Theme::candidatePaths()) {
                    if (fs::exists(candidate)) {
                        apply(candidate, ("Found " + candidate).c_str());
                        break;
                    }
                }
                continue;
            }
            if (source != watched) {
                watched = source;
                seen = stamp(source);
                continue;
            }
            const auto now = stamp(source);
            if (now == seen) continue;
            // matugen writes its templates one after another; let it finish
            // so a half-written file is never read.
            std::this_thread::sleep_for(std::chrono::milliseconds(400));
            if (stamp(source) != now) continue;  // still changing; next round
            seen = now;
            apply(source, "Wallpaper colours changed");
        }
    });
}

void Runtime::stopThemeWatch() {
    if (!theme_watch_enabled_.exchange(false)) {
        return;
    }
    if (theme_watch_thread_.joinable()) {
        theme_watch_thread_.join();
    }
}

}  // namespace kb::cfg
