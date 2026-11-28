#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <shared_mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "keyboard_configurator/json.hpp"

namespace kb::cfg {

class ConfigLoader;
class Runtime;
class DeviceTransport;
class EffectEngine;
struct EffectSchema;

// The configurator: a small web app served by the daemon, opened with
// `sinoctl ui`. The page and its JSON API live on one loopback port.
//
// A server on localhost can be reached by any website the user visits, so
// every request must pass all of these:
//   * the socket is bound to 127.0.0.1 only;
//   * Host is exactly 127.0.0.1:<port> or localhost:<port>, which defeats
//     DNS rebinding (the attacker's page would send its own host name);
//   * an Origin header, when present, is this server's own origin, and
//     Sec-Fetch-Site, when present, is same-origin or none;
//   * the request carries this run's random token, either in the session
//     cookie set when `sinoctl ui` opens /?token=..., or in an
//     X-Sinodragon-Token header; the cookie is HttpOnly and SameSite=Strict;
//   * a POST must be application/json, which a cross-site form cannot send.
//
// The server outlives Runtime restarts (a [device] change rebuilds the
// runtime), so the token and port stay valid for an open window; attach()
// and detach() swap the runtime underneath it.
class WebServer {
public:
    struct Environment {
        std::string window_source;  // "niri", "hyprland", ... or empty
        std::function<std::vector<std::string>()> input_devices;
    };

    WebServer(const ConfigLoader& loader, std::string config_path, int port,
              std::string token = {});
    ~WebServer();

    WebServer(const WebServer&) = delete;
    WebServer& operator=(const WebServer&) = delete;

    // Binds the port, or the next free one of the following nine. False when
    // none could be bound; the daemon runs on without a configurator.
    bool start();
    void stop();

    void attach(Runtime* runtime, Environment environment);
    void detach();

    [[nodiscard]] int port() const noexcept { return port_; }
    // http://127.0.0.1:<port>/?token=<token>
    [[nodiscard]] std::string url() const;

    struct Response {
        int status{200};
        std::string content_type{"application/json"};
        std::string body;
        std::vector<std::pair<std::string, std::string>> headers;
    };
    // Exposed for tests: the response to one raw HTTP request, security checks
    // included. Event streams are not served this way.
    Response handleForTest(const std::string& raw_request);

private:
    struct Request {
        std::string method;
        std::string path;
        std::map<std::string, std::string> query;
        std::map<std::string, std::string> headers;  // lowercased names
        std::string body;
        bool keep_alive{true};
    };

    struct Preview {
        std::unique_ptr<EffectEngine> engine;
        std::chrono::steady_clock::time_point started;
        std::chrono::steady_clock::time_point last_sent{};
        int fps{15};
        json::Value layers;
    };

    void acceptLoop();
    void serveConnection(int fd);
    void housekeeping();
    void streamEvents(int fd, const Request& request);

    // 0 when more bytes are needed, 1 when a request was taken, -1 when the
    // bytes can never be a request we accept.
    static int parseRequest(std::string& buffer, Request& out);
    [[nodiscard]] bool hostAllowed(const std::string& host) const;
    [[nodiscard]] bool originAllowed(const Request& request) const;
    [[nodiscard]] bool authorised(const Request& request) const;

    Response route(const Request& request);
    Response api(const Request& request, Runtime& runtime);
    Response serveAsset(const std::string& path, bool set_cookie);

    Response bootstrap(Runtime& runtime);
    json::Value statusJson(Runtime& runtime);
    json::Value effectsJson();
    json::Value configJson();
    json::Value baseModel();
    json::Value validateModel(const json::Value& model, Runtime& runtime, bool run_loader);
    json::Value validateToml(const std::string& text, Runtime& runtime);
    Response save(const json::Value& body, Runtime& runtime);
    Response preview(const json::Value& body, Runtime& runtime);
    Response palettes(const json::Value& body, Runtime& runtime);
    json::Value readUiState() const;
    void writeUiState(const json::Value& state);

    const EffectSchema* schemaFor(const std::string& type);

    const ConfigLoader& loader_;
    std::string config_path_;
    int requested_port_;
    int port_{0};
    std::string token_;

    int listen_fd_{-1};
    std::atomic<bool> stopping_{false};
    std::thread accept_thread_;
    std::thread housekeeping_thread_;

    std::mutex conn_mutex_;
    std::condition_variable conn_cv_;
    std::set<int> open_fds_;
    int active_threads_{0};

    // Runtime under a reader/writer lock: requests read, (de)attach writes.
    mutable std::shared_mutex runtime_mutex_;
    Runtime* runtime_{nullptr};
    Environment environment_;
    std::atomic<std::uint64_t> generation_{0};

    std::mutex schema_mutex_;
    std::map<std::string, std::shared_ptr<EffectSchema>> schemas_;
    std::vector<std::string> effect_order_;

    // Off-screen previews, per client (one per open page) and preview id.
    std::mutex previews_mutex_;
    std::map<std::string, std::map<std::string, Preview>> previews_;
    std::unique_ptr<DeviceTransport> null_transport_;

    // Which page holds the live edit, and when its event stream went away.
    std::mutex live_mutex_;
    std::string live_owner_;
    std::map<std::string, int> streams_;  // open event streams per client
    std::chrono::steady_clock::time_point live_owner_left_{};
};

}  // namespace kb::cfg
