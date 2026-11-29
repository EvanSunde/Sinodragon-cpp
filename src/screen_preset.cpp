#include "keyboard_configurator/screen_preset.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <iostream>
#include <mutex>
#include <thread>

#include "keyboard_configurator/effect_schema.hpp"

#ifdef SINODRAGON_HAVE_SCREENCOPY
#include <poll.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>

#include "keyboard_configurator/window_source.hpp"
#include "wlr-screencopy-unstable-v1-client-protocol.h"
#endif

namespace kb::cfg {

namespace {

double nowSeconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

#ifdef SINODRAGON_HAVE_SCREENCOPY

// One Wayland connection on its own thread. Everything Wayland happens on
// that thread; render threads only read the published grid.
class Capture {
public:
    static Capture& get() {
        static Capture instance;
        return instance;
    }

    ScreenColors::Snapshot sample(int cols, int rows, double fps, const std::string& output) {
        last_use_.store(nowSeconds());
        {
            std::lock_guard<std::mutex> lock(mutex_);
            want_cols_ = std::clamp(cols, 1, 64);
            want_rows_ = std::clamp(rows, 1, 32);
            want_fps_ = std::clamp(fps, 1.0, 30.0);
            want_output_ = output;
        }
        if (!started_.exchange(true)) thread_ = std::thread(&Capture::run, this);
        std::lock_guard<std::mutex> lock(mutex_);
        return snapshot_;
    }

    ~Capture() {
        quit_.store(true);
        if (thread_.joinable()) thread_.join();
    }

private:
    struct Output {
        Capture* owner{nullptr};
        wl_output* wl{nullptr};
        uint32_t id{0};
        std::string name;
    };

    // --- connection ---------------------------------------------------------
    static std::string displaySocket() {
        if (const char* name = std::getenv("WAYLAND_DISPLAY"); name && *name) {
            const std::string path = name[0] == '/' ? name : runtimeDir() + "/" + name;
            if (socketIsLive(path)) return path;
        }
        // Started by systemd before the session exported WAYLAND_DISPLAY:
        // find the compositor's socket the way the window sources do.
        std::vector<std::string> candidates;
        for (const auto& p : matchingEntries(runtimeDir(), "wayland-", "")) {
            if (p.size() < 5 || p.compare(p.size() - 5, 5, ".lock") != 0) candidates.push_back(p);
        }
        return newestLiveSocket(candidates);
    }

    bool connect() {
        const std::string socket = displaySocket();
        if (socket.empty()) {
            publishStatus("no Wayland display found");
            return false;
        }
        display_ = wl_display_connect(socket.c_str());
        if (!display_) {
            publishStatus("cannot connect to " + socket);
            return false;
        }
        registry_ = wl_display_get_registry(display_);
        static const wl_registry_listener listener = {&Capture::onGlobal, &Capture::onGlobalRemove};
        wl_registry_add_listener(registry_, &listener, this);
        wl_display_roundtrip(display_);
        wl_display_roundtrip(display_);
        if (!shm_ || !manager_) {
            publishStatus("this compositor has no wlr-screencopy");
            disconnect();
            return false;
        }
        return true;
    }

    void disconnect() {
        endFrame();
        freeBuffer();
        for (auto& o : outputs_) {
            if (o->wl) wl_output_destroy(o->wl);
        }
        outputs_.clear();
        if (manager_) zwlr_screencopy_manager_v1_destroy(manager_);
        if (shm_) wl_shm_destroy(shm_);
        if (registry_) wl_registry_destroy(registry_);
        if (display_) wl_display_disconnect(display_);
        manager_ = nullptr;
        shm_ = nullptr;
        registry_ = nullptr;
        display_ = nullptr;
    }

    static void onGlobal(void* data, wl_registry* registry, uint32_t id, const char* iface, uint32_t version) {
        auto* self = static_cast<Capture*>(data);
        if (std::string(iface) == wl_shm_interface.name) {
            self->shm_ = static_cast<wl_shm*>(wl_registry_bind(registry, id, &wl_shm_interface, 1));
        } else if (std::string(iface) == zwlr_screencopy_manager_v1_interface.name) {
            self->manager_version_ = std::min<uint32_t>(version, 3);
            self->manager_ = static_cast<zwlr_screencopy_manager_v1*>(
                wl_registry_bind(registry, id, &zwlr_screencopy_manager_v1_interface, self->manager_version_));
        } else if (std::string(iface) == wl_output_interface.name) {
            auto out = std::make_unique<Output>();
            out->owner = self;
            out->id = id;
            out->wl = static_cast<wl_output*>(
                wl_registry_bind(registry, id, &wl_output_interface, std::min<uint32_t>(version, 4)));
            static const wl_output_listener listener = {
                [](void*, wl_output*, int32_t, int32_t, int32_t, int32_t, int32_t, const char*, const char*, int32_t) {},
                [](void*, wl_output*, uint32_t, int32_t, int32_t, int32_t) {},
                [](void*, wl_output*) {},
                [](void*, wl_output*, int32_t) {},
                [](void* d, wl_output*, const char* name) { static_cast<Output*>(d)->name = name; },
                [](void*, wl_output*, const char*) {},
            };
            wl_output_add_listener(out->wl, &listener, out.get());
            self->outputs_.push_back(std::move(out));
        }
    }

    static void onGlobalRemove(void* data, wl_registry*, uint32_t id) {
        auto* self = static_cast<Capture*>(data);
        for (auto it = self->outputs_.begin(); it != self->outputs_.end(); ++it) {
            if ((*it)->id != id) continue;
            if (self->frame_output_ == it->get()) self->endFrame();
            wl_output_destroy((*it)->wl);
            self->outputs_.erase(it);
            return;
        }
    }

    // --- one frame --------------------------------------------------------
    void endFrame() {
        if (frame_) zwlr_screencopy_frame_v1_destroy(frame_);
        frame_ = nullptr;
        frame_output_ = nullptr;
    }

    void freeBuffer() {
        if (buffer_) wl_buffer_destroy(buffer_);
        if (data_) munmap(data_, size_);
        buffer_ = nullptr;
        data_ = nullptr;
        size_ = 0;
    }

    bool ensureBuffer() {
        if (buffer_ && bw_ == w_ && bh_ == h_ && bstride_ == stride_ && bformat_ == format_) return true;
        freeBuffer();
        if (stride_ < w_ * 4) return false;
        size_ = static_cast<std::size_t>(stride_) * h_;
        const int fd = memfd_create("sinodragon-screen", MFD_CLOEXEC);
        if (fd < 0) return false;
        if (ftruncate(fd, static_cast<off_t>(size_)) < 0) {
            close(fd);
            return false;
        }
        data_ = mmap(nullptr, size_, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (data_ == MAP_FAILED) {
            data_ = nullptr;
            close(fd);
            return false;
        }
        wl_shm_pool* pool = wl_shm_create_pool(shm_, fd, static_cast<int32_t>(size_));
        buffer_ = wl_shm_pool_create_buffer(pool, 0, static_cast<int32_t>(w_), static_cast<int32_t>(h_),
                                            static_cast<int32_t>(stride_), format_);
        wl_shm_pool_destroy(pool);
        close(fd);
        bw_ = w_;
        bh_ = h_;
        bstride_ = stride_;
        bformat_ = format_;
        return true;
    }

    static bool supported(uint32_t f) {
        return f == WL_SHM_FORMAT_ARGB8888 || f == WL_SHM_FORMAT_XRGB8888 || f == WL_SHM_FORMAT_ABGR8888 ||
               f == WL_SHM_FORMAT_XBGR8888;
    }

    void copy() {
        if (!format_ok_ || !ensureBuffer()) {
            endFrame();
            return;
        }
        zwlr_screencopy_frame_v1_copy(frame_, buffer_);
    }

    void capture(Output* out) {
        format_ok_ = false;
        y_invert_ = false;
        frame_output_ = out;
        frame_started_ = nowSeconds();
        frame_ = zwlr_screencopy_manager_v1_capture_output(manager_, 0, out->wl);
        static const zwlr_screencopy_frame_v1_listener listener = {
            [](void* d, zwlr_screencopy_frame_v1*, uint32_t format, uint32_t w, uint32_t h, uint32_t stride) {
                auto* self = static_cast<Capture*>(d);
                if (!self->format_ok_ && supported(format)) {
                    self->format_ok_ = true;
                    self->format_ = format;
                    self->w_ = w;
                    self->h_ = h;
                    self->stride_ = stride;
                }
                if (self->manager_version_ < 3) self->copy();
            },
            [](void* d, zwlr_screencopy_frame_v1*, uint32_t flags) {
                static_cast<Capture*>(d)->y_invert_ = flags & ZWLR_SCREENCOPY_FRAME_V1_FLAGS_Y_INVERT;
            },
            [](void* d, zwlr_screencopy_frame_v1*, uint32_t, uint32_t, uint32_t) {
                auto* self = static_cast<Capture*>(d);
                self->analyse();
                self->endFrame();
            },
            [](void* d, zwlr_screencopy_frame_v1*) { static_cast<Capture*>(d)->endFrame(); },
            [](void*, zwlr_screencopy_frame_v1*, uint32_t, uint32_t, uint32_t, uint32_t) {},
            [](void*, zwlr_screencopy_frame_v1*, uint32_t, uint32_t, uint32_t) {},
            [](void* d, zwlr_screencopy_frame_v1*) { static_cast<Capture*>(d)->copy(); },
        };
        zwlr_screencopy_frame_v1_add_listener(frame_, &listener, this);
    }

    // A grid of average colours from a few thousand sample points: enough
    // for 96 keys, and nowhere near touching every pixel.
    void analyse() {
        int cols, rows;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            cols = want_cols_;
            rows = want_rows_;
        }
        const bool bgr = format_ == WL_SHM_FORMAT_ABGR8888 || format_ == WL_SHM_FORMAT_XBGR8888;
        const int ri = bgr ? 0 : 2, bi = bgr ? 2 : 0;
        constexpr int SX = 6, SY = 5;
        ScreenColors::Snapshot snap;
        snap.cols = cols;
        snap.rows = rows;
        snap.live = true;
        snap.cells.resize(static_cast<std::size_t>(cols * rows));
        const auto* base = static_cast<const uint8_t*>(data_);
        for (int cy = 0; cy < rows; ++cy) {
            for (int cx = 0; cx < cols; ++cx) {
                double r = 0, g = 0, b = 0;
                for (int sy = 0; sy < SY; ++sy) {
                    uint32_t y = static_cast<uint32_t>((cy + (sy + 0.5) / SY) * h_ / rows);
                    if (y_invert_) y = h_ - 1 - y;
                    const uint8_t* row = base + static_cast<std::size_t>(y) * stride_;
                    for (int sx = 0; sx < SX; ++sx) {
                        const auto x = static_cast<uint32_t>((cx + (sx + 0.5) / SX) * w_ / cols);
                        const uint8_t* p = row + static_cast<std::size_t>(x) * 4;
                        r += p[ri];
                        g += p[1];
                        b += p[bi];
                    }
                }
                const double n = SX * SY;
                snap.cells[static_cast<std::size_t>(cy * cols + cx)] = {
                    static_cast<uint8_t>(r / n), static_cast<uint8_t>(g / n), static_cast<uint8_t>(b / n)};
            }
        }
        std::lock_guard<std::mutex> lock(mutex_);
        snapshot_ = std::move(snap);
    }

    Output* chooseOutput(const std::string& wanted) {
        for (auto& o : outputs_) {
            if (!wanted.empty() && o->name == wanted) return o.get();
        }
        return outputs_.empty() ? nullptr : outputs_.front().get();
    }

    void publishStatus(const std::string& why) {
        std::lock_guard<std::mutex> lock(mutex_);
        snapshot_.live = false;
        snapshot_.status = why;
        if (why != last_logged_) {
            std::cerr << "[Screen] " << why << "; the screen layer stays dark.\n";
            last_logged_ = why;
        }
    }

    void run() {
        double next_capture = 0.0, idle_since = -1.0, retry_at = 0.0;
        while (!quit_.load()) {
            const double now = nowSeconds();
            const bool wanted = now - last_use_.load() < 3.0;
            if (!wanted) {
                // Nobody is looking: no captures at all. Let the connection
                // go after a while too, so an idle daemon holds nothing.
                if (display_ && idle_since < 0.0) idle_since = now;
                if (display_ && now - idle_since > 30.0) disconnect();
                std::this_thread::sleep_for(std::chrono::milliseconds(250));
                continue;
            }
            idle_since = -1.0;
            if (!display_) {
                if (now < retry_at || !connect()) {
                    retry_at = std::max(retry_at, now + 5.0);
                    std::this_thread::sleep_for(std::chrono::milliseconds(250));
                    continue;
                }
            }
            double fps;
            std::string output;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                fps = want_fps_;
                output = want_output_;
            }
            if (frame_ && now - frame_started_ > 2.0) endFrame();  // no answer: ask again
            if (!frame_ && now >= next_capture) {
                if (Output* out = chooseOutput(output)) {
                    capture(out);
                    next_capture = now + 1.0 / fps;
                }
            }
            wl_display_flush(display_);
            pollfd p{wl_display_get_fd(display_), POLLIN, 0};
            const int timeout = std::max(1, static_cast<int>((next_capture - nowSeconds()) * 1000.0));
            while (wl_display_prepare_read(display_) != 0) wl_display_dispatch_pending(display_);
            if (::poll(&p, 1, std::min(timeout, 100)) > 0 && (p.revents & POLLIN)) {
                if (wl_display_read_events(display_) < 0) {
                    disconnect();  // the compositor went away; reconnect later
                    retry_at = nowSeconds() + 2.0;
                    continue;
                }
            } else {
                wl_display_cancel_read(display_);
            }
            if (wl_display_dispatch_pending(display_) < 0) {
                disconnect();
                retry_at = nowSeconds() + 2.0;
            }
        }
        if (display_) disconnect();
    }

    // Wayland state: capture thread only.
    wl_display* display_{nullptr};
    wl_registry* registry_{nullptr};
    wl_shm* shm_{nullptr};
    zwlr_screencopy_manager_v1* manager_{nullptr};
    uint32_t manager_version_{1};
    std::vector<std::unique_ptr<Output>> outputs_;
    zwlr_screencopy_frame_v1* frame_{nullptr};
    Output* frame_output_{nullptr};
    double frame_started_{0.0};
    bool format_ok_{false}, y_invert_{false};
    uint32_t format_{0}, w_{0}, h_{0}, stride_{0};
    wl_buffer* buffer_{nullptr};
    void* data_{nullptr};
    std::size_t size_{0};
    uint32_t bw_{0}, bh_{0}, bstride_{0}, bformat_{0};
    std::string last_logged_;

    // Shared with render threads.
    std::mutex mutex_;
    ScreenColors::Snapshot snapshot_;
    int want_cols_{16}, want_rows_{6};
    double want_fps_{12.0};
    std::string want_output_;
    std::atomic<double> last_use_{0.0};
    std::atomic<bool> started_{false};
    std::atomic<bool> quit_{false};
    std::thread thread_;
};

#endif  // SINODRAGON_HAVE_SCREENCOPY

}  // namespace

bool ScreenColors::available() {
#ifdef SINODRAGON_HAVE_SCREENCOPY
    return true;
#else
    return false;
#endif
}

ScreenColors::Snapshot ScreenColors::sample(int cols, int rows, double fps, const std::string& output) {
#ifdef SINODRAGON_HAVE_SCREENCOPY
    return Capture::get().sample(cols, rows, fps, output);
#else
    (void)cols, (void)rows, (void)fps, (void)output;
    Snapshot s;
    s.status = "built without Wayland screencopy support";
    return s;
#endif
}

void ScreenPreset::configure(const ParameterMap& params) {
    if (auto it = params.find("mode"); it != params.end()) mode_ = it->second == "average" ? "average" : "mirror";
    if (auto it = params.find("output"); it != params.end()) output_ = it->second;
    param::number(params, "fps", fps_);
    param::number(params, "saturation", saturation_);
    param::number(params, "smoothing", smoothing_);
    param::number(params, "brightness", brightness_);
    fps_ = std::clamp(fps_, 1.0, 30.0);
    saturation_ = std::clamp(saturation_, 0.0, 3.0);
    smoothing_ = std::clamp(smoothing_, 0.0, 2.0);
    brightness_ = std::clamp(brightness_, 0.1, 2.0);
}

void ScreenPreset::render(const KeyboardModel& model, double t, KeyColorFrame& frame) {
    const std::size_t total = model.keyCount();
    if (frame.size() != total) frame.resize(total);
    board_.ensure(model);
    const int cols = static_cast<int>(std::lround(board_.width));
    const int rows = static_cast<int>(std::lround(board_.height));
    const auto snap = ScreenColors::sample(cols, rows, fps_, output_);
    if (r_.size() != total) {
        r_.assign(total, 0.0);
        g_.assign(total, 0.0);
        b_.assign(total, 0.0);
    }
    const double dt = last_time_ < 0.0 ? 1.0 : std::clamp(t - last_time_, 0.0, 1.0);
    last_time_ = t;
    // Ease towards the screen instead of jumping: a scene cut glides.
    const double follow = smoothing_ <= 0.0 ? 1.0 : 1.0 - std::exp(-dt / smoothing_);

    double ar = 0, ag = 0, ab = 0;
    if (snap.live && mode_ == "average") {
        for (const auto& c : snap.cells) {
            ar += c.r;
            ag += c.g;
            ab += c.b;
        }
        const double n = std::max<std::size_t>(1, snap.cells.size());
        ar /= n;
        ag /= n;
        ab /= n;
    }
    for (std::size_t k = 0; k < total; ++k) {
        double r = fallback_.r, g = fallback_.g, b = fallback_.b;
        if (snap.live && snap.cols > 0 && snap.rows > 0) {
            if (mode_ == "average") {
                r = ar;
                g = ag;
                b = ab;
            } else {
                const int cx = std::clamp(static_cast<int>(board_.x[k] * snap.cols / board_.width), 0, snap.cols - 1);
                const int cy = std::clamp(static_cast<int>(board_.y[k] * snap.rows / board_.height), 0, snap.rows - 1);
                const RgbColor c = snap.cells[static_cast<std::size_t>(cy * snap.cols + cx)];
                r = c.r;
                g = c.g;
                b = c.b;
            }
            // Screen colours averaged over a region come out greyish; lift
            // the saturation so they read as colours on an LED.
            const double lum = 0.2126 * r + 0.7152 * g + 0.0722 * b;
            r = (lum + (r - lum) * saturation_) * brightness_;
            g = (lum + (g - lum) * saturation_) * brightness_;
            b = (lum + (b - lum) * saturation_) * brightness_;
        }
        r_[k] += (r - r_[k]) * follow;
        g_[k] += (g - g_[k]) * follow;
        b_[k] += (b - b_[k]) * follow;
        frame.setColor(k, {static_cast<std::uint8_t>(std::clamp(std::lround(r_[k]), 0L, 255L)),
                           static_cast<std::uint8_t>(std::clamp(std::lround(g_[k]), 0L, 255L)),
                           static_cast<std::uint8_t>(std::clamp(std::lround(b_[k]), 0L, 255L))});
    }
}

EffectSchema ScreenPreset::describe() const {
    return {"Screen ambience", "reactive",
            "The keyboard takes the colours on your screen, live, like TV ambilight. Captures only "
            "while this layer is shown.",
            {
                schema::choice("mode", {"mirror", "average"}, "mirror",
                               "mirror: each key shows the part of the screen above it. average: the "
                               "whole board glows with the screen's overall colour."),
                schema::real("fps", 1.0, 30.0, 1.0, 10.0,
                             "Captures per second. 10 looks live. Each capture makes the compositor "
                             "copy the screen off the GPU: about 0.5% of a core per fps."),
                schema::real("saturation", 0.0, 3.0, 0.05, 1.35,
                             "Colour boost. Averaged screen colours look greyish on LEDs; 1.2-1.6 "
                             "brings them back."),
                schema::real("smoothing", 0.0, 2.0, 0.01, 0.15,
                             "Seconds to glide to a new colour, so scene cuts don't flash."),
                schema::real("brightness", 0.1, 2.0, 0.05, 1.0, "Overall brightness of the copied colours."),
                schema::text("output", "",
                             "Which screen to follow by its name, e.g. eDP-1 or DP-2. Empty follows "
                             "the first screen."),
            }};
}

}  // namespace kb::cfg
