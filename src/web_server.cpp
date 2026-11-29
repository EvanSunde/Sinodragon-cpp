#include "keyboard_configurator/web_server.hpp"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#define TOML_EXCEPTIONS 1
#include <toml++/toml.hpp>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <sstream>

#include "keyboard_configurator/config_loader.hpp"
#include "keyboard_configurator/config_model.hpp"
#include "keyboard_configurator/device_transport.hpp"
#include "keyboard_configurator/effect_engine.hpp"
#include "keyboard_configurator/runtime.hpp"
#include "keyboard_configurator/theme.hpp"
#include "sinodragon_ui_assets.hpp"

#include <libevdev/libevdev.h>

namespace kb::cfg {

using json::Value;
namespace fs = std::filesystem;

namespace {

constexpr std::size_t kMaxHeaderBytes = 16 * 1024;
constexpr std::size_t kMaxBodyBytes = 2 * 1024 * 1024;
constexpr int kMaxConnections = 64;
constexpr std::size_t kMaxPreviewsPerClient = 64;

// Never drives a device: off-screen engines only render.
class NullTransport : public DeviceTransport {
public:
    std::string id() const override { return "offscreen"; }
    bool connect(const KeyboardModel&) override { return true; }
    bool sendFrame(const KeyboardModel&, const std::vector<std::uint8_t>&) override { return true; }
};

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string trim(const std::string& s) {
    const auto b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return {};
    const auto e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

std::string urlDecode(const std::string& in) {
    std::string out;
    for (std::size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '%' && i + 2 < in.size() && std::isxdigit(static_cast<unsigned char>(in[i + 1])) &&
            std::isxdigit(static_cast<unsigned char>(in[i + 2]))) {
            out.push_back(static_cast<char>(std::stoi(in.substr(i + 1, 2), nullptr, 16)));
            i += 2;
        } else if (in[i] == '+') {
            out.push_back(' ');
        } else {
            out.push_back(in[i]);
        }
    }
    return out;
}

bool constantTimeEquals(const std::string& a, const std::string& b) {
    if (a.size() != b.size() || a.empty()) return false;
    unsigned char diff = 0;
    for (std::size_t i = 0; i < a.size(); ++i) diff |= static_cast<unsigned char>(a[i] ^ b[i]);
    return diff == 0;
}

std::string randomToken() {
    std::random_device rd;
    static const char* hex = "0123456789abcdef";
    std::string out;
    for (int i = 0; i < 32; ++i) {
        const unsigned v = rd();
        out.push_back(hex[v & 15]);
        out.push_back(hex[(v >> 4) & 15]);
    }
    return out;  // 256 bits
}

std::string base64(const std::vector<std::uint8_t>& data) {
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((data.size() + 2) / 3 * 4);
    std::size_t i = 0;
    for (; i + 2 < data.size(); i += 3) {
        const unsigned n = (data[i] << 16) | (data[i + 1] << 8) | data[i + 2];
        out += t[(n >> 18) & 63];
        out += t[(n >> 12) & 63];
        out += t[(n >> 6) & 63];
        out += t[n & 63];
    }
    if (i < data.size()) {
        const unsigned n = (data[i] << 16) | (i + 1 < data.size() ? data[i + 1] << 8 : 0);
        out += t[(n >> 18) & 63];
        out += t[(n >> 12) & 63];
        out += i + 1 < data.size() ? t[(n >> 6) & 63] : '=';
        out += '=';
    }
    return out;
}

std::string frameB64(const std::vector<RgbColor>& colors) {
    std::vector<std::uint8_t> bytes;
    bytes.reserve(colors.size() * 3);
    for (const auto& c : colors) {
        bytes.push_back(c.r);
        bytes.push_back(c.g);
        bytes.push_back(c.b);
    }
    return base64(bytes);
}

const char* statusText(int status) {
    switch (status) {
        case 200: return "OK";
        case 204: return "No Content";
        case 400: return "Bad Request";
        case 401: return "Unauthorized";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 413: return "Payload Too Large";
        case 415: return "Unsupported Media Type";
        case 422: return "Unprocessable Entity";
        case 429: return "Too Many Requests";
        case 500: return "Internal Server Error";
        case 503: return "Service Unavailable";
        default: return "Error";
    }
}

bool sendAll(int fd, const std::string& data) {
    std::size_t sent = 0;
    while (sent < data.size()) {
        const ssize_t n = ::send(fd, data.data() + sent, data.size() - sent, MSG_NOSIGNAL);
        if (n > 0) {
            sent += static_cast<std::size_t>(n);
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            return false;
        }
    }
    return true;
}

WebServer::Response jsonResponse(const Value& v, int status = 200) {
    WebServer::Response r;
    r.status = status;
    r.body = v.dump();
    return r;
}

WebServer::Response error(int status, const std::string& message) {
    Value v;
    v["error"] = Value(message);
    return jsonResponse(v, status);
}

std::string serialize(const WebServer::Response& r, bool keep_alive) {
    std::ostringstream out;
    out << "HTTP/1.1 " << r.status << ' ' << statusText(r.status) << "\r\n"
        << "Content-Type: " << r.content_type << "\r\n"
        << "Content-Length: " << r.body.size() << "\r\n"
        << "Cache-Control: no-store\r\n"
        << "X-Content-Type-Options: nosniff\r\n"
        << "X-Frame-Options: DENY\r\n"
        << "Referrer-Policy: no-referrer\r\n"
        << "Cross-Origin-Resource-Policy: same-origin\r\n"
        << "Connection: " << (keep_alive ? "keep-alive" : "close") << "\r\n";
    for (const auto& [k, v] : r.headers) out << k << ": " << v << "\r\n";
    out << "\r\n" << r.body;
    return out.str();
}

const char* kLockedPage =
    "<!doctype html><meta charset=utf-8><title>Sinodragon</title>"
    "<style>body{font:15px system-ui;background:#0a0c11;color:#e8ebf2;display:grid;place-items:center;"
    "height:100vh;margin:0}div{max-width:440px;padding:24px}code{background:#1a1f2a;padding:2px 6px;"
    "border-radius:6px}</style><div><h2>Open the configurator with <code>sinoctl ui</code></h2>"
    "<p>This address needs the one-time link that command prints, so other websites cannot "
    "change your keyboard.</p></div>";

}  // namespace

WebServer::WebServer(const ConfigLoader& loader, std::string config_path, int port, std::string token)
    : loader_(loader),
      config_path_(std::move(config_path)),
      requested_port_(port),
      token_(token.empty() ? randomToken() : std::move(token)),
      null_transport_(std::make_unique<NullTransport>()) {}

WebServer::~WebServer() {
    stop();
}

bool WebServer::start() {
    for (int attempt = 0; attempt < 10; ++attempt) {
        const int port = requested_port_ + attempt;
        const int fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (fd < 0) return false;
        const int yes = 1;
        ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(static_cast<std::uint16_t>(port));
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (::bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0 && ::listen(fd, 32) == 0) {
            listen_fd_ = fd;
            port_ = port;
            if (port == 0) {  // tests ask for any free port
                socklen_t len = sizeof(addr);
                ::getsockname(fd, reinterpret_cast<sockaddr*>(&addr), &len);
                port_ = ntohs(addr.sin_port);
            }
            break;
        }
        ::close(fd);
    }
    if (listen_fd_ < 0) {
        std::cerr << "[UI] Not serving the configurator: ports " << requested_port_ << '-'
                  << requested_port_ + 9 << " are all in use.\n";
        return false;
    }
    stopping_.store(false);
    accept_thread_ = std::thread(&WebServer::acceptLoop, this);
    housekeeping_thread_ = std::thread(&WebServer::housekeeping, this);
    std::cout << "[UI] Configurator on http://127.0.0.1:" << port_ << "/ (open it with `sinoctl ui`).\n";
    return true;
}

void WebServer::stop() {
    if (listen_fd_ < 0 || stopping_.exchange(true)) return;
    ::shutdown(listen_fd_, SHUT_RDWR);
    ::close(listen_fd_);
    if (accept_thread_.joinable()) accept_thread_.join();
    if (housekeeping_thread_.joinable()) housekeeping_thread_.join();
    std::unique_lock<std::mutex> lock(conn_mutex_);
    for (int fd : open_fds_) ::shutdown(fd, SHUT_RDWR);
    conn_cv_.wait(lock, [this] { return active_threads_ == 0; });
    listen_fd_ = -1;
}

void WebServer::attach(Runtime* runtime, Environment environment) {
    {
        std::unique_lock<std::shared_mutex> lock(runtime_mutex_);
        runtime_ = runtime;
        environment_ = std::move(environment);
        generation_.fetch_add(1);
    }
    if (runtime != nullptr && port_ > 0) runtime->setUiUrl(url());
}

void WebServer::detach() {
    std::unique_lock<std::shared_mutex> lock(runtime_mutex_);
    {
        // Preview engines point at the runtime's keyboard model.
        std::lock_guard<std::mutex> guard(previews_mutex_);
        previews_.clear();
    }
    runtime_ = nullptr;
    environment_ = {};
    generation_.fetch_add(1);
}

std::string WebServer::url() const {
    return "http://127.0.0.1:" + std::to_string(port_) + "/?token=" + token_;
}

// --- Connections -----------------------------------------------------------

void WebServer::acceptLoop() {
    while (!stopping_.load()) {
        const int fd = ::accept4(listen_fd_, nullptr, nullptr, SOCK_CLOEXEC);
        if (fd < 0) {
            if (stopping_.load()) break;
            if (errno == EINTR || errno == ECONNABORTED) continue;
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            continue;
        }
        {
            std::lock_guard<std::mutex> guard(conn_mutex_);
            if (active_threads_ >= kMaxConnections || stopping_.load()) {
                ::close(fd);
                continue;
            }
            ++active_threads_;
            open_fds_.insert(fd);
        }
        timeval tv{15, 0};
        ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        const int one = 1;
        ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
        std::thread([this, fd] {
            serveConnection(fd);
            std::lock_guard<std::mutex> guard(conn_mutex_);
            open_fds_.erase(fd);
            ::close(fd);
            --active_threads_;
            conn_cv_.notify_all();
        }).detach();
    }
}

void WebServer::serveConnection(int fd) {
    std::string buffer;
    char chunk[16384];
    while (!stopping_.load()) {
        Request request;
        int parsed = parseRequest(buffer, request);
        while (parsed == 0) {
            const ssize_t n = ::recv(fd, chunk, sizeof(chunk), 0);
            if (n <= 0) return;
            buffer.append(chunk, static_cast<std::size_t>(n));
            parsed = parseRequest(buffer, request);
        }
        if (parsed < 0) {
            sendAll(fd, serialize(error(400, "Malformed request"), false));
            return;
        }
        if (request.method == "GET" && request.path == "/api/events") {
            // Same checks as everything else, then the connection becomes a stream.
            Response check;
            if (!hostAllowed(request.headers["host"]) || !originAllowed(request)) {
                sendAll(fd, serialize(error(403, "Forbidden"), false));
                return;
            }
            if (!authorised(request)) {
                sendAll(fd, serialize(error(401, "Run `sinoctl ui` to open the configurator."), false));
                return;
            }
            streamEvents(fd, request);
            return;
        }
        Response response = route(request);
        if (!sendAll(fd, serialize(response, request.keep_alive)) || !request.keep_alive) return;
    }
}

int WebServer::parseRequest(std::string& buffer, Request& out) {
    const auto header_end = buffer.find("\r\n\r\n");
    if (header_end == std::string::npos) {
        return buffer.size() > kMaxHeaderBytes ? -1 : 0;
    }
    std::istringstream head(buffer.substr(0, header_end));
    std::string line;
    std::getline(head, line);
    std::istringstream rl(line);
    std::string target, version;
    rl >> out.method >> target >> version;
    if (out.method.empty() || target.empty() || target[0] != '/' || version.rfind("HTTP/1.", 0) != 0) {
        return -1;
    }
    out.keep_alive = version == "HTTP/1.1";
    std::size_t content_length = 0;
    while (std::getline(head, line)) {
        const auto colon = line.find(':');
        if (colon == std::string::npos) continue;
        const std::string name = lower(trim(line.substr(0, colon)));
        const std::string value = trim(line.substr(colon + 1));
        if (name == "content-length") {
            try {
                content_length = static_cast<std::size_t>(std::stoul(value));
            } catch (...) {
                return -1;
            }
        } else if (name == "transfer-encoding") {
            return -1;
        } else if (name == "connection") {
            const std::string v = lower(value);
            if (v == "close") out.keep_alive = false;
            if (v == "keep-alive") out.keep_alive = true;
        }
        // A repeated security header is suspicious; keep the first.
        out.headers.emplace(name, value);
    }
    if (content_length > kMaxBodyBytes) return -1;
    const std::size_t body_start = header_end + 4;
    if (buffer.size() < body_start + content_length) return 0;
    out.body = buffer.substr(body_start, content_length);
    buffer.erase(0, body_start + content_length);

    const auto q = target.find('?');
    out.path = urlDecode(target.substr(0, q));
    if (q != std::string::npos) {
        std::stringstream qs(target.substr(q + 1));
        std::string pair;
        while (std::getline(qs, pair, '&')) {
            const auto eq = pair.find('=');
            out.query[urlDecode(pair.substr(0, eq))] = eq == std::string::npos ? "" : urlDecode(pair.substr(eq + 1));
        }
    }
    return 1;
}

bool WebServer::hostAllowed(const std::string& host) const {
    const std::string h = lower(host);
    const std::string p = ":" + std::to_string(port_);
    return h == "127.0.0.1" + p || h == "localhost" + p;
}

bool WebServer::originAllowed(const Request& request) const {
    const auto origin = request.headers.find("origin");
    if (origin != request.headers.end()) {
        const std::string o = lower(origin->second);
        const std::string p = ":" + std::to_string(port_);
        if (o != "http://127.0.0.1" + p && o != "http://localhost" + p) return false;
    }
    const auto site = request.headers.find("sec-fetch-site");
    if (site != request.headers.end()) {
        const std::string s = lower(site->second);
        if (s != "same-origin" && s != "none") return false;
    }
    return true;
}

bool WebServer::authorised(const Request& request) const {
    const auto header = request.headers.find("x-sinodragon-token");
    if (header != request.headers.end() && constantTimeEquals(header->second, token_)) return true;
    const auto cookie = request.headers.find("cookie");
    if (cookie == request.headers.end()) return false;
    const std::string name = "sino_" + std::to_string(port_) + "=";
    std::stringstream ss(cookie->second);
    std::string part;
    while (std::getline(ss, part, ';')) {
        part = trim(part);
        if (part.rfind(name, 0) == 0 && constantTimeEquals(part.substr(name.size()), token_)) return true;
    }
    return false;
}

WebServer::Response WebServer::handleForTest(const std::string& raw_request) {
    std::string buffer = raw_request;
    Request request;
    if (parseRequest(buffer, request) != 1) return error(400, "Malformed request");
    return route(request);
}

// --- Routing ---------------------------------------------------------------

WebServer::Response WebServer::route(const Request& request) {
    const auto host = request.headers.find("host");
    if (host == request.headers.end() || !hostAllowed(host->second)) {
        return error(403, "This server only answers to 127.0.0.1 and localhost.");
    }
    if (!originAllowed(request)) {
        return error(403, "Cross-origin requests are not allowed.");
    }

    const bool is_api = request.path.rfind("/api/", 0) == 0;
    if (!is_api) {
        if (request.method != "GET" && request.method != "HEAD") return error(405, "Method not allowed");
        // `sinoctl ui` opens /?token=...: trade it for the session cookie.
        const auto token = request.query.find("token");
        const bool fresh_token = token != request.query.end() && constantTimeEquals(token->second, token_);
        if (!fresh_token && !authorised(request)) {
            Response r;
            r.status = 401;
            r.content_type = "text/html; charset=utf-8";
            r.body = kLockedPage;
            return r;
        }
        return serveAsset(request.path == "/" ? "/index.html" : request.path, fresh_token);
    }

    if (!authorised(request)) return error(401, "Run `sinoctl ui` to open the configurator.");
    if (request.method == "POST") {
        const auto type = request.headers.find("content-type");
        if (type == request.headers.end() || lower(type->second).rfind("application/json", 0) != 0) {
            return error(415, "POST bodies must be application/json.");
        }
    } else if (request.method != "GET") {
        return error(405, "Method not allowed");
    }

    std::shared_lock<std::shared_mutex> lock(runtime_mutex_);
    if (runtime_ == nullptr) return error(503, "The daemon is restarting; try again in a moment.");
    try {
        return api(request, *runtime_);
    } catch (const json::ParseError& ex) {
        return error(400, ex.what());
    } catch (const std::exception& ex) {
        return error(500, ex.what());
    }
}

WebServer::Response WebServer::serveAsset(const std::string& path, bool set_cookie) {
    for (std::size_t i = 0; i < ui_assets::kAssetCount; ++i) {
        const auto& a = ui_assets::kAssets[i];
        if (path != a.path) continue;
        Response r;
        r.content_type = a.type;
        r.body.assign(reinterpret_cast<const char*>(a.data), a.size);
        if (std::string(a.type).rfind("text/html", 0) == 0) {
            r.headers.emplace_back("Content-Security-Policy",
                                   "default-src 'self'; script-src 'self'; style-src 'self' 'unsafe-inline'; "
                                   "img-src 'self' data: blob:; connect-src 'self'; frame-ancestors 'none'; "
                                   "base-uri 'none'; form-action 'none'");
        }
        if (set_cookie) {
            r.headers.emplace_back("Set-Cookie", "sino_" + std::to_string(port_) + "=" + token_ +
                                                     "; Path=/; HttpOnly; SameSite=Strict");
        }
        return r;
    }
    return error(404, "Not found");
}

WebServer::Response WebServer::api(const Request& request, Runtime& runtime) {
    const std::string& p = request.path;
    const bool get = request.method == "GET";
    const Value body = request.body.empty() ? Value() : json::parse(request.body);

    if (get && p == "/api/bootstrap") return bootstrap(runtime);
    if (get && p == "/api/status") return jsonResponse(statusJson(runtime));
    if (get && p == "/api/effects") return jsonResponse(effectsJson());
    if (get && p == "/api/config") return jsonResponse(configJson());
    if (get && (p == "/api/profiles" || p == "/api/zones" || p == "/api/mappings" ||
                p == "/api/title_rules" || p == "/api/shortcuts")) {
        return jsonResponse(configJson()[p.substr(5)]);
    }
    if (get && p == "/api/recent") {
        Value out{json::Array{}};
        for (const auto& w : runtime.recentWindows()) {
            Value v;
            v["class"] = Value(w.window_class);
            v["title"] = Value(w.title);
            v["last"] = Value(w.last_seen);
            v["count"] = Value(w.count);
            out.push(v);
        }
        return jsonResponse(out);
    }
    if (get && p == "/api/games") return jsonResponse(statusJson(runtime)["games"]);
    if (get && p == "/api/chroma") return jsonResponse(statusJson(runtime)["chroma"]);
    if (p == "/api/brightness") {
        if (!get) runtime.execute("brightness " + std::to_string(std::clamp(static_cast<int>(body["value"].asNumber(100)), 0, 100)));
        Value v;
        v["value"] = Value(runtime.brightness());
        return jsonResponse(v);
    }
    if (get) return error(404, "No such endpoint");

    if (p == "/api/command") {
        const std::string cmd = body["command"].str();
        const std::string verb = cmd.substr(0, cmd.find(' '));
        // The page never needs these; refusing them keeps a confused or
        // compromised page from stopping the daemon.
        if (verb == "quit" || verb == "exit" || verb == "watch" || verb == "frame") {
            return error(403, "'" + verb + "' is not available from the configurator.");
        }
        Value v;
        v["reply"] = Value(runtime.execute(cmd));
        return jsonResponse(v);
    }
    if (p == "/api/live") {
        const std::string client = body["client"].str();
        if (body["clear"].asBool(false)) {
            runtime.clearLiveProfile();
            std::lock_guard<std::mutex> guard(live_mutex_);
            live_owner_.clear();
            return jsonResponse(Value(json::Object{}));
        }
        const std::string err = runtime.setLiveProfile(body["profile"].str(), body["layers"], body["zones"]);
        if (!err.empty()) return error(422, err);
        std::lock_guard<std::mutex> guard(live_mutex_);
        live_owner_ = client;
        return jsonResponse(Value(json::Object{}));
    }
    if (p == "/api/validate") {
        if (body["toml"].isString()) return jsonResponse(validateToml(body["toml"].asString(), runtime));
        return jsonResponse(validateModel(body["config"], runtime, true));
    }
    if (p == "/api/save") return save(body, runtime);
    if (p == "/api/export") {
        Value v;
        v["toml"] = Value(configmodel::profileToToml(
            body["name"].str("profile"), body["profile"],
            [this](const std::string& t) { return schemaFor(t); }, false));
        return jsonResponse(v);
    }
    if (p == "/api/import") {
        Value result = validateToml(body["toml"].str(), runtime);
        const bool ok = result["ok"].asBool();
        return jsonResponse(result, ok ? 200 : 422);
    }
    if (p == "/api/preview") return preview(body, runtime);
    if (p == "/api/palettes") return palettes(body, runtime);
    if (p == "/api/led") {
        // Live colour balance and gamma while a slider moves; saving writes
        // them to the config, and a reload re-applies whatever is saved.
        const auto& rgb = body["color_balance"].array();
        if (rgb.size() != 3) return error(422, "color_balance must be three numbers.");
        const double balance[3] = {rgb[0].asNumber(1), rgb[1].asNumber(1), rgb[2].asNumber(1)};
        runtime.setLedCorrection(balance, body["gamma"].asNumber(1.0));
        return jsonResponse(Value(json::Object{}));
    }
    if (p == "/api/test-press") {
        // A synthetic keypress, so a reaction can be previewed without typing.
        // It goes through the same bus as real presses, so the keyboard and
        // every off-screen preview react to it.
        const KeyboardModel& model = runtime.model();
        std::optional<std::size_t> index;
        if (body["key"].isString()) index = model.indexForKey(body["key"].asString());
        if (!index) {
            std::vector<std::size_t> real;
            const auto& labels = model.keyLabels();
            for (std::size_t i = 0; i < labels.size(); ++i) {
                if (labels[i] != "NAN") real.push_back(i);
            }
            if (real.empty()) return error(422, "This board has no keys.");
            static std::mt19937 rng{std::random_device{}()};
            index = real[std::uniform_int_distribution<std::size_t>(0, real.size() - 1)(rng)];
        }
        runtime.keyActivity()->recordKeyPress(*index);
        runtime.keyActivity()->recordKeyRelease(*index);
        Value v;
        v["key"] = Value(model.keyLabels()[*index]);
        return jsonResponse(v);
    }
    if (p == "/api/ui-state") {
        writeUiState(body);
        return jsonResponse(Value(json::Object{}));
    }
    return error(404, "No such endpoint");
}

// --- Data ------------------------------------------------------------------

const EffectSchema* WebServer::schemaFor(const std::string& type) {
    std::lock_guard<std::mutex> guard(schema_mutex_);
    if (schemas_.empty()) {
        for (const auto& id : loader_.registry().listPresetIds()) {
            auto schema = std::make_shared<EffectSchema>(loader_.registry().create(id)->describe());
            if (schema->name.empty()) schema->name = id;
            if (schema->category.empty()) schema->category = "utility";
            schemas_[id] = std::move(schema);
            effect_order_.push_back(id);
        }
    }
    const auto it = schemas_.find(type);
    return it == schemas_.end() ? nullptr : it->second.get();
}

Value WebServer::effectsJson() {
    schemaFor("");
    static const std::vector<std::string> kCategoryOrder = {"ambient", "reactive", "status", "utility", "game"};
    std::vector<std::pair<std::string, const EffectSchema*>> list;
    {
        std::lock_guard<std::mutex> guard(schema_mutex_);
        for (const auto& [id, s] : schemas_) list.emplace_back(id, s.get());
    }
    std::sort(list.begin(), list.end(), [](const auto& a, const auto& b) {
        const auto ca = std::find(kCategoryOrder.begin(), kCategoryOrder.end(), a.second->category) - kCategoryOrder.begin();
        const auto cb = std::find(kCategoryOrder.begin(), kCategoryOrder.end(), b.second->category) - kCategoryOrder.begin();
        return ca != cb ? ca < cb : a.second->name < b.second->name;
    });
    Value out{json::Array{}};
    for (const auto& [id, s] : list) {
        Value e;
        e["id"] = Value(id);
        e["name"] = Value(s->name);
        e["category"] = Value(s->category);
        e["description"] = Value(s->description);
        Value params{json::Array{}};
        for (const auto& spec : s->params) {
            Value v;
            v["key"] = Value(spec.key);
            v["type"] = Value(paramTypeName(spec.type));
            v["help"] = Value(spec.help);
            if (!spec.group.empty()) v["group"] = Value(spec.group);
            if (spec.optional) v["optional"] = Value(true);
            if (spec.open) v["open"] = Value(true);
            using T = ParamSpec::Type;
            const std::string& d = spec.default_value;
            switch (spec.type) {
                case T::Float:
                case T::Int:
                    v["min"] = Value(spec.min);
                    v["max"] = Value(spec.max);
                    v["step"] = Value(spec.step);
                    try {
                        v["default"] = Value(std::stod(d));
                    } catch (...) {
                        v["default"] = Value(spec.min);
                    }
                    break;
                case T::Bool: v["default"] = Value(d == "true"); break;
                case T::ColorList:
                case T::KeyList: {
                    Value list{json::Array{}};
                    std::stringstream ss(d);
                    std::string part;
                    while (std::getline(ss, part, ',')) {
                        part = trim(part);
                        if (!part.empty()) list.push(Value(part));
                    }
                    v["default"] = list;
                    break;
                }
                case T::Enum: {
                    Value opts{json::Array{}};
                    for (const auto& o : spec.options) opts.push(Value(o));
                    v["options"] = opts;
                    v["default"] = Value(d);
                    break;
                }
                default: v["default"] = Value(d); break;
            }
            params.push(v);
        }
        e["params"] = params;
        out.push(e);
    }
    return out;
}

Value WebServer::configJson() {
    std::set<std::string> managed;
    configmodel::LoadOptions options;
    options.managed_profiles = &managed;
    const auto merged = configmodel::loadMerged(config_path_, {}, options);
    return configmodel::toModel(*merged, managed);
}

Value WebServer::baseModel() {
    configmodel::LoadOptions options;
    options.include_managed = false;
    const auto merged = configmodel::loadMerged(config_path_, {}, options);
    return configmodel::toModel(*merged);
}

Value WebServer::statusJson(Runtime& runtime) {
    Value s = runtime.statusJson();
    Value comp;
    comp["name"] = Value(environment_.window_source);
    comp["connected"] = Value(!environment_.window_source.empty());
    s["compositor"] = comp;
    Value input;
    Value devices{json::Array{}};
    if (environment_.input_devices) {
        for (const auto& d : environment_.input_devices()) devices.push(Value(d));
    }
    input["devices"] = devices;
    s["input"] = input;
    s["ui_port"] = Value(port_);
    s["theme"] = runtime.themeJson();
    return s;
}

WebServer::Response WebServer::bootstrap(Runtime& runtime) {
    const KeyboardModel& model = runtime.model();
    Value out;
    out["effects"] = effectsJson();
    Value layout{json::Array{}};
    for (const auto& row : model.layout()) {
        Value r{json::Array{}};
        for (const auto& label : row) r.push(Value(label));
        layout.push(r);
    }
    out["layout"] = layout;
    // Keycode names for the hover card, by key index.
    Value keycodes{json::Array{}};
    {
        std::vector<std::string> names(model.keyCount());
        if (model.hasKeycodeMap()) {
            for (int code = 0; code < KEY_MAX; ++code) {
                if (auto idx = model.indexForKeycode(code); idx && *idx < names.size() && names[*idx].empty()) {
                    const char* name = libevdev_event_code_get_name(EV_KEY, static_cast<unsigned>(code));
                    names[*idx] = name != nullptr ? name : std::to_string(code);
                }
            }
        }
        for (auto& n : names) keycodes.push(n.empty() ? Value() : Value(n));
    }
    out["keycodes"] = keycodes;
    out["config"] = configJson();
    out["settings"] = configmodel::settingsSchemaJson();
    out["status"] = statusJson(runtime);
    Value recent{json::Array{}};
    for (const auto& w : runtime.recentWindows()) {
        Value v;
        v["class"] = Value(w.window_class);
        v["title"] = Value(w.title);
        v["last"] = Value(w.last_seen);
        v["count"] = Value(w.count);
        recent.push(v);
    }
    out["recent"] = recent;
    out["ui"] = readUiState();
    Value warnings{json::Array{}};
    for (const auto& w : runtime.configWarnings()) warnings.push(Value(w));
    out["warnings"] = warnings;
    return jsonResponse(out);
}

Value WebServer::validateModel(const Value& model, Runtime& runtime, bool run_loader) {
    const auto lookup = [this](const std::string& t) { return schemaFor(t); };
    auto issues = configmodel::checkModel(model, lookup, runtime.model());
    // A problem that is already on disk loads today (the loader is lenient),
    // so it is reported but does not block saving; only new ones do.
    const Value current = configJson();
    auto at = [](const Value& root, const std::string& path) {
        const Value* v = &root;
        std::stringstream ss(path);
        std::string part;
        while (std::getline(ss, part, '.')) {
            if (v->isArray()) {
                try {
                    const std::size_t i = std::stoul(part);
                    if (i >= v->array().size()) return Value();
                    v = &v->array()[i];
                } catch (...) {
                    return Value();
                }
            } else {
                if (!v->has(part)) return Value();
                v = &(*v)[part];
            }
        }
        return *v;
    };
    for (auto& issue : issues) {
        if (issue.warning || issue.path.empty()) continue;
        const Value now = at(model, issue.path);
        if (!now.isNull() && now == at(current, issue.path)) {
            issue.warning = true;
            issue.message += " It is already in your config and loads, so it does not block saving.";
        }
    }
    // A wallpaper colour that does not exist falls back to @accent in the
    // loader: worth a note, not a blocker.
    {
        const auto theme = runtime.theme();
        for (const auto& [name, prof] : model["profiles"].object()) {
            const auto& layers = prof["layers"].array();
            for (std::size_t i = 0; i < layers.size(); ++i) {
                for (const auto& [key, v] : layers[i]["params"].object()) {
                    const std::string text = configmodel::paramToString(v);
                    if (!Theme::hasToken(text)) continue;
                    std::vector<std::string> unknown;
                    (void)theme->resolve(text, &unknown);
                    for (const auto& u : unknown) {
                        issues.push_back({"profiles." + name + ".layers." + std::to_string(i) + ".params." + key,
                                          "There is no wallpaper colour @" + u + "; @accent is used instead.", true, 0});
                    }
                }
            }
        }
    }
    const bool errors = std::any_of(issues.begin(), issues.end(), [](const auto& i) { return !i.warning; });
    Value out;
    if (!errors && run_loader) {
        // The real loader, over exactly the files a save would write.
        const auto plan = configmodel::planSave(model, baseModel(), config_path_, lookup);
        try {
            const RuntimeConfig loaded = loader_.loadFromFile(config_path_, plan.files);
            for (const auto& w : loaded.warnings) issues.push_back({"", w, true, 0});
        } catch (const std::exception& ex) {
            issues.push_back({"", ex.what(), false, 0});
        }
        Value changes{json::Array{}};
        for (const auto& c : plan.summary) changes.push(Value(c));
        out["changes"] = changes;
    }
    out["issues"] = configmodel::issuesToJson(issues);
    out["ok"] = Value(std::none_of(issues.begin(), issues.end(), [](const auto& i) { return !i.warning; }));
    return out;
}

Value WebServer::validateToml(const std::string& text, Runtime& runtime) {
    Value out;
    std::vector<configmodel::Issue> issues;
    toml::table tbl;
    try {
        tbl = toml::parse(text, "snippet.toml");
    } catch (const toml::parse_error& err) {
        issues.push_back({"", std::string(err.description()), false, static_cast<int>(err.source().begin.line)});
        out["issues"] = configmodel::issuesToJson(issues);
        out["ok"] = Value(false);
        return out;
    }
    // A bare [[layers]] list is accepted too, as one profile.
    if (!tbl.contains("profiles") && tbl.contains("layers")) {
        toml::table wrapped;
        toml::table profile;
        profile.insert("layers", *tbl.get("layers"));
        toml::table profiles;
        profiles.insert("imported", std::move(profile));
        wrapped.insert("profiles", std::move(profiles));
        tbl = std::move(wrapped);
    }
    std::map<std::string, int> lines;
    Value snippet = configmodel::toModel(tbl, {}, &lines);
    if (snippet["profiles"].object().empty()) {
        issues.push_back({"", "No profile found. Expected [[profiles.<name>.layers]] tables.", false, 1});
    }
    // Check the snippet's profiles against the current zones and board.
    Value current = configJson();
    Value check = current;
    check["profiles"] = snippet["profiles"];
    check["mappings"] = Value(json::Object{});
    check["title_rules"] = Value(json::Array{});
    for (auto issue : configmodel::checkModel(check, [this](const std::string& t) { return schemaFor(t); }, runtime.model())) {
        if (issue.path.rfind("profiles.", 0) != 0) continue;
        for (std::string key = issue.path; !key.empty(); key = key.substr(0, key.rfind('.') == std::string::npos ? 0 : key.rfind('.'))) {
            if (auto it = lines.find(key); it != lines.end()) {
                issue.line = it->second;
                break;
            }
            if (key.find('.') == std::string::npos) break;
        }
        issues.push_back(issue);
    }
    if (std::none_of(issues.begin(), issues.end(), [](const auto& i) { return !i.warning; })) {
        // Finally the real loader, with the snippet as an extra profiles.d file.
        try {
            (void)loader_.loadFromFile(config_path_, {{"zz-import-check.toml", text}});
        } catch (const std::exception& ex) {
            issues.push_back({"", ex.what(), false, 0});
        }
    }
    out["profiles"] = snippet["profiles"];
    out["issues"] = configmodel::issuesToJson(issues);
    out["ok"] = Value(std::none_of(issues.begin(), issues.end(), [](const auto& i) { return !i.warning; }));
    return out;
}

WebServer::Response WebServer::save(const Value& body, Runtime& runtime) {
    const Value& model = body["config"];
    if (!model["profiles"].isObject()) return error(400, "Expected {\"config\": {...}}");
    Value check = validateModel(model, runtime, true);
    if (!check["ok"].asBool()) {
        Value out = check;
        out["error"] = Value("Nothing was saved: the config has problems.");
        return jsonResponse(out, 422);
    }
    const auto plan = configmodel::planSave(model, baseModel(), config_path_,
                                            [this](const std::string& t) { return schemaFor(t); });
    const std::string err = configmodel::applyPlan(plan, config_path_);
    if (!err.empty()) return error(500, err);
    Value out;
    Value written{json::Array{}};
    for (const auto& [name, content] : plan.files) {
        Value f;
        f["file"] = Value((configmodel::profilesDir(config_path_) / name).string());
        f["deleted"] = Value(!content.has_value());
        written.push(f);
    }
    out["files"] = written;
    Value changes{json::Array{}};
    for (const auto& c : plan.summary) changes.push(Value(c));
    out["changes"] = changes;
    out["reload"] = Value(plan.files.empty() ? std::string("Nothing changed on disk.") : runtime.reload());
    out["ok"] = Value(true);
    out["config"] = configJson();
    return jsonResponse(out);
}

// Colour sets generated from the wallpaper for one effect: one per harmony
// (or just the one asked for), all from the same seed so a set can be found
// again. Values are typed by the effect's schema, ready to drop into a layer.
WebServer::Response WebServer::palettes(const Value& body, Runtime& runtime) {
    const std::string effect = body["effect"].str();
    const EffectSchema* schema = schemaFor(effect);
    if (schema == nullptr) return error(422, "Unknown effect \"" + effect + "\".");
    unsigned seed = static_cast<unsigned>(body["seed"].asNumber(-1));
    if (!body["seed"].isNumber()) {
        static std::mt19937 rng{std::random_device{}()};
        seed = std::uniform_int_distribution<unsigned>(1, 99999)(rng);
    }
    const std::string lead = body["lead"].str("primary");
    std::vector<std::string> harmonies;
    if (body["harmony"].isString()) {
        harmonies.push_back(body["harmony"].asString());
    } else {
        for (const auto& h : Theme::harmonies()) {
            if (h != "random") harmonies.push_back(h);
        }
    }
    const auto theme = runtime.theme();
    Value list{json::Array{}};
    for (const auto& harmony : harmonies) {
        if (std::find(Theme::harmonies().begin(), Theme::harmonies().end(), harmony) == Theme::harmonies().end()) {
            return error(422, "Unknown harmony \"" + harmony + "\".");
        }
        Value values;
        for (const auto& [key, text] : theme->variation(harmony, seed).palette(effect, lead)) {
            const ParamSpec* spec = nullptr;
            for (const auto& p : schema->params) {
                if (p.key == key) spec = &p;
            }
            if (spec != nullptr && spec->type == ParamSpec::Type::ColorList) {
                Value arr{json::Array{}};
                std::stringstream ss(text);
                for (std::string item; std::getline(ss, item, ',');) arr.push(Value(trim(item)));
                values[key] = arr;
            } else if (spec != nullptr && (spec->type == ParamSpec::Type::Float || spec->type == ParamSpec::Type::Int)) {
                try {
                    values[key] = Value(std::stod(text));
                } catch (...) {
                    values[key] = Value(text);
                }
            } else {
                values[key] = Value(text);
            }
        }
        Value entry;
        entry["harmony"] = Value(harmony);
        entry["values"] = values.isNull() ? Value(json::Object{}) : values;
        list.push(entry);
    }
    Value out;
    out["seed"] = Value(seed);
    out["palettes"] = list;
    return jsonResponse(out);
}

WebServer::Response WebServer::preview(const Value& body, Runtime& runtime) {
    const std::string client = body["client"].str();
    const std::string id = body["id"].str();
    if (client.empty()) return error(400, "preview needs a client id");
    std::unique_ptr<EffectEngine> engine;
    configmodel::LayerStack stack;
    const bool remove = body["remove"].asBool(false) || body["clear"].asBool(false);
    if (!remove) {
        try {
            stack = configmodel::buildStack(body["layers"], body["zones"], runtime.model(), loader_.registry(),
                                            runtime.theme().get());
        } catch (const std::exception& ex) {
            return error(422, ex.what());
        }
        engine = std::make_unique<EffectEngine>(runtime.model(), *null_transport_);
        const std::size_t count = stack.presets.size();
        engine->setPresets(std::move(stack.presets), std::move(stack.masks));
        engine->setLayerStyles(std::move(stack.styles));
        for (std::size_t i = 0; i < count; ++i) engine->setPresetEnabled(i, false);
        for (std::size_t i : stack.draw_list) engine->setPresetEnabled(i, true);
        engine->setDrawList(stack.draw_list);
        // Shared with the keyboard, so previews of reactive effects react to
        // real typing and meters show real numbers.
        engine->setKeyActivityProvider(runtime.keyActivity());
        engine->setSystemState(runtime.systemState());
        engine->setChromaState(runtime.chromaState());
    }
    std::lock_guard<std::mutex> guard(previews_mutex_);
    auto& mine = previews_[client];
    if (body["clear"].asBool(false)) {
        mine.clear();
    } else if (remove) {
        mine.erase(id);
    } else {
        if (mine.size() >= kMaxPreviewsPerClient && !mine.count(id)) return error(429, "Too many previews");
        auto& p = mine[id];
        // Keep the clock running across an update so animations do not jump.
        if (!p.engine) p.started = std::chrono::steady_clock::now();
        p.engine = std::move(engine);
        p.fps = std::clamp(static_cast<int>(body["fps"].asNumber(15)), 1, 60);
        p.layers = body["layers"];
    }
    return jsonResponse(Value(json::Object{}));
}

Value WebServer::readUiState() const {
    std::ifstream in(fs::absolute(config_path_).parent_path() / "ui-state.json");
    if (!in) return Value(json::Object{});
    std::stringstream ss;
    ss << in.rdbuf();
    try {
        return json::parse(ss.str());
    } catch (...) {
        return Value(json::Object{});
    }
}

void WebServer::writeUiState(const Value& state) {
    Value clean;
    clean["favorites"] = state["favorites"].isArray() ? state["favorites"] : Value(json::Array{});
    clean["tags"] = state["tags"].isObject() ? state["tags"] : Value(json::Object{});
    const fs::path path = fs::absolute(config_path_).parent_path() / "ui-state.json";
    const fs::path tmp = path.string() + ".tmp";
    {
        std::ofstream out(tmp, std::ios::trunc);
        out << clean.dump() << '\n';
    }
    std::error_code ec;
    fs::rename(tmp, path, ec);
}

// --- Event stream ------------------------------------------------------------

void WebServer::streamEvents(int fd, const Request& request) {
    const auto it = request.query.find("client");
    const std::string client = it == request.query.end() ? std::string{} : it->second.substr(0, 64);
    {
        std::lock_guard<std::mutex> guard(live_mutex_);
        ++streams_[client];
    }
    const std::string head =
        "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nCache-Control: no-store\r\n"
        "X-Content-Type-Options: nosniff\r\nConnection: keep-alive\r\n\r\nretry: 1500\n\n";
    bool ok = sendAll(fd, head);

    std::uint64_t seen_generation = generation_.load();
    std::uint64_t last_seq = 0;
    std::string last_status;
    std::string last_recent;
    auto last_status_check = std::chrono::steady_clock::time_point{};
    auto last_ping = std::chrono::steady_clock::now();
    std::vector<RgbColor> frame;

    while (ok && !stopping_.load()) {
        const auto now = std::chrono::steady_clock::now();
        std::string out;
        int interval = 33;
        {
            std::shared_lock<std::shared_mutex> lock(runtime_mutex_);
            if (generation_.load() != seen_generation) {
                seen_generation = generation_.load();
                // The runtime was rebuilt: previews are gone; the page re-sends them.
                out += "event: reset\ndata: {}\n\n";
                last_status.clear();
            }
            if (runtime_ != nullptr) {
                Runtime& rt = *runtime_;
                interval = std::clamp(rt.frameIntervalMs(), 16, 100);
                if (rt.frameSeq() != last_seq) {
                    last_seq = rt.latestFrame(frame);
                    out += "event: frame\ndata: {\"rgb\":\"" + frameB64(frame) + "\"}\n\n";
                }
                {
                    std::lock_guard<std::mutex> guard(previews_mutex_);
                    auto mine = previews_.find(client);
                    if (mine != previews_.end()) {
                        for (auto& [id, p] : mine->second) {
                            if (!p.engine || now - p.last_sent < std::chrono::milliseconds(1000 / p.fps)) continue;
                            p.last_sent = now;
                            p.engine->renderFrame(std::chrono::duration<double>(now - p.started).count());
                            out += "event: preview\ndata: {\"id\":" + json::quote(id) + ",\"rgb\":\"" +
                                   frameB64(p.engine->frame().colors()) + "\"}\n\n";
                        }
                    }
                }
                if (now - last_status_check > std::chrono::milliseconds(500)) {
                    last_status_check = now;
                    const std::string status = statusJson(rt).dump();
                    if (status != last_status) {
                        last_status = status;
                        out += "event: status\ndata: " + status + "\n\n";
                    }
                    Value recent{json::Array{}};
                    for (const auto& w : rt.recentWindows()) {
                        Value v;
                        v["class"] = Value(w.window_class);
                        v["title"] = Value(w.title);
                        v["last"] = Value(w.last_seen);
                        v["count"] = Value(w.count);
                        recent.push(v);
                    }
                    const std::string r = recent.dump();
                    if (r != last_recent) {
                        last_recent = r;
                        out += "event: recent\ndata: " + r + "\n\n";
                    }
                }
            } else if (last_status != "offline") {
                last_status = "offline";
                out += "event: restarting\ndata: {}\n\n";
            }
        }
        if (now - last_ping > std::chrono::seconds(15)) {
            last_ping = now;
            out += ": ping\n\n";
        }
        if (!out.empty()) ok = sendAll(fd, out);
        std::this_thread::sleep_for(std::chrono::milliseconds(interval));
    }

    std::lock_guard<std::mutex> guard(live_mutex_);
    if (--streams_[client] <= 0) {
        streams_.erase(client);
        if (client == live_owner_) live_owner_left_ = std::chrono::steady_clock::now();
        std::lock_guard<std::mutex> pguard(previews_mutex_);
        previews_.erase(client);
    }
}

void WebServer::housekeeping() {
    // A page that holds a live edit and then goes away (closed tab, crashed
    // browser) must not leave the keyboard stuck on it.
    while (!stopping_.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        bool clear = false;
        {
            std::lock_guard<std::mutex> guard(live_mutex_);
            if (!live_owner_.empty() && !streams_.count(live_owner_) &&
                live_owner_left_ != std::chrono::steady_clock::time_point{} &&
                std::chrono::steady_clock::now() - live_owner_left_ > std::chrono::seconds(4)) {
                live_owner_.clear();
                live_owner_left_ = {};
                clear = true;
            }
        }
        if (clear) {
            std::shared_lock<std::shared_mutex> lock(runtime_mutex_);
            if (runtime_ != nullptr) {
                runtime_->clearLiveProfile();
                std::cout << "[UI] The configurator page went away; dropped its live edit.\n";
            }
        }
    }
}

}  // namespace kb::cfg
