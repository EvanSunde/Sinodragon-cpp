#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace kb::cfg {

struct WindowInfo {
    std::string window_class;
    std::string title;
};

// A source of "the focused window changed" events. Backends exist for
// Hyprland, niri, sway/i3 and X11; which one runs is decided by the
// environment unless the config names one.
class WindowSource {
public:
    using Callback = std::function<void(const WindowInfo&)>;

    virtual ~WindowSource() = default;

    [[nodiscard]] virtual std::string id() const = 0;

    // Starts watching. The callback runs on the source's own thread.
    virtual void start(Callback callback) = 0;
    virtual void stop() = 0;
};

// Socket discovery that does not trust the daemon's own environment. A daemon
// started by systemd before the compositor (or one that outlived a compositor
// restart) has a stale or empty $NIRI_SOCKET / $HYPRLAND_INSTANCE_SIGNATURE /
// $SWAYSOCK, so each backend falls back to looking in $XDG_RUNTIME_DIR for a
// socket that is actually accepting connections. Empty when there is none.
[[nodiscard]] std::string runtimeDir();
[[nodiscard]] bool socketIsLive(const std::string& path);
// Newest live socket among `candidates` (by modification time).
[[nodiscard]] std::string newestLiveSocket(const std::vector<std::string>& candidates);
// Entries of `dir` named <prefix>*<suffix>, as full paths.
[[nodiscard]] std::vector<std::string> matchingEntries(const std::string& dir,
                                                       const std::string& prefix,
                                                       const std::string& suffix);

// True when this backend's compositor appears to be the one running.
[[nodiscard]] bool hyprlandAvailable();
[[nodiscard]] bool niriAvailable();
[[nodiscard]] bool swayAvailable();
[[nodiscard]] bool x11Available();

// Backends compiled into this build, best first.
[[nodiscard]] std::vector<std::string> availableWindowSources();

// `preferred` comes from `[hypr] window_source`; "auto" (or empty) picks the
// first backend whose compositor is actually present. When none is present yet
// -- the usual case for a daemon started at login before the compositor -- it
// returns a source that keeps looking and hands over to the right backend once
// one appears. Returns nullptr only for "none"/"off" or an X11 request in a
// build without X11.
[[nodiscard]] std::unique_ptr<WindowSource> createWindowSource(const std::string& preferred,
                                                               const std::string& events_socket);

}  // namespace kb::cfg
