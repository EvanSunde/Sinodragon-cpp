// The configurator: effect schemas, the profiles.d config model, validation
// and the web server's security checks.
//
//   ctest --test-dir build        (or: build/ui_test tests)

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <regex>
#include <set>
#include <sstream>
#include <string>

#include "keyboard_configurator/config_loader.hpp"
#include "keyboard_configurator/config_model.hpp"
#include "keyboard_configurator/json.hpp"
#include "keyboard_configurator/preset_catalog.hpp"
#include "keyboard_configurator/runtime.hpp"
#include "keyboard_configurator/web_server.hpp"

using namespace kb::cfg;
namespace fs = std::filesystem;
using json::Value;

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << '\n';
    if (!ok) {
        ++failures;
    }
}

void write(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path) << text;
}

const std::regex kHex("^#[0-9a-fA-F]{6}$");

std::vector<std::string> split(const std::string& text) {
    std::vector<std::string> out;
    std::stringstream ss(text);
    std::string part;
    while (std::getline(ss, part, ',')) {
        if (!part.empty()) out.push_back(part);
    }
    return out;
}

// --- Schemas ---------------------------------------------------------------

void testSchemas(const PresetRegistry& registry) {
    static const std::set<std::string> kCategories = {"ambient", "reactive", "game", "status", "utility"};
    const auto ids = registry.listPresetIds();
    check(ids.size() == 35, "35 built-in effects");
    int params = 0;
    for (const auto& id : ids) {
        auto preset = registry.create(id);
        const EffectSchema s = preset->describe();
        const std::string at = id + ": ";
        check(!s.name.empty() && !s.description.empty(), at + "has a name and a description");
        check(kCategories.count(s.category) == 1, at + "category '" + s.category + "' is known");
        std::set<std::string> keys;
        ParameterMap defaults;
        for (const auto& p : s.params) {
            ++params;
            const std::string pat = at + p.key + ": ";
            check(keys.insert(p.key).second, pat + "listed once");
            // A help text that only restates the key explains nothing.
            check(p.help.size() >= 25, pat + "help says what it does");
            using T = ParamSpec::Type;
            switch (p.type) {
                case T::Float:
                case T::Int: {
                    const double d = std::stod(p.default_value);
                    check(p.min < p.max && p.step > 0, pat + "range and step make sense");
                    check(d >= p.min - 1e-9 && d <= p.max + 1e-9, pat + "default " + p.default_value + " is in range");
                    if (p.type == T::Int) check(std::floor(d) == d, pat + "integer default");
                    break;
                }
                case T::Bool:
                    check(p.default_value == "true" || p.default_value == "false", pat + "boolean default");
                    break;
                case T::Color:
                    check(std::regex_match(p.default_value, kHex), pat + "default is #RRGGBB");
                    break;
                case T::ColorList: {
                    bool ok = true;
                    for (const auto& c : split(p.default_value)) ok = ok && std::regex_match(c, kHex);
                    check(ok, pat + "default palette is #RRGGBB,...");
                    break;
                }
                case T::Enum:
                    check(!p.options.empty(), pat + "has options");
                    check(p.open || std::find(p.options.begin(), p.options.end(), p.default_value) != p.options.end(),
                          pat + "default is one of the options");
                    break;
                default: break;
            }
            if (!p.optional && !p.default_value.empty()) defaults[p.key] = p.default_value;
        }
        // Every described default must be something configure() accepts.
        bool configured = true;
        try {
            registry.create(id)->configure(defaults);
        } catch (const std::exception& ex) {
            configured = false;
            std::cout << "      " << ex.what() << '\n';
        }
        check(configured, at + "configure() accepts all the defaults");
    }
    check(params > 150, "effects describe their settings (" + std::to_string(params) + ")");

    // The shared keypress reaction is described with each effect's own default.
    auto reactiveDefault = [&](const std::string& id) {
        for (const auto& p : registry.create(id)->describe().params) {
            if (p.key == "reactive") return p.default_value;
        }
        return std::string("missing");
    };
    for (const char* id : {"liquid_plasma", "smoke", "rainbow_wave", "star_matrix", "doom_fire", "matrix_rain",
                           "reaction_diffusion", "space_colonization", "reactive_ripple"}) {
        check(reactiveDefault(id) == "true", std::string(id) + " reacts to typing by default");
    }
    for (const char* id : {"static_color", "key_map"}) {
        check(reactiveDefault(id) == "false", std::string(id) + " does not react unless asked");
    }
    bool color_open = false;
    for (const auto& p : registry.create("smoke")->describe().params) {
        if (p.key == "reactive_color") color_open = p.open && p.group == "Reacting to typing";
    }
    check(color_open, "reactive_color takes auto, rainbow or a colour, in the shared section");
}

// --- Config model ------------------------------------------------------------

const char* kConfig = R"(# hand-written, with a comment that must survive
[device]
  name = "Test"
  vendor_id = 1
  product_id = 2
  packet_header = [8, 10]
  packet_length = 300
  layout = "layout.csv"
  transport = "logging"

[hypr]
  enabled = false

[apps]
  default_profile = "calm"
  [apps.mappings]
    kitty = "calm"
    Code = { profile = "busy", shortcut = "code" }

[zones]
  wasd = ["W", "A", "S", "D"]
  arrows = ["Up", "Down", "Left", "Right"]

[shortcuts.code]
  color = "#ff0000"
  ctrl = ["C", "V"]

[profiles.calm]
  [[profiles.calm.layers]]
    type = "static_color"
    color = "#101010"

[profiles.busy]
  [[profiles.busy.layers]]
    type = "static_color"
    color = "#000000"
  [[profiles.busy.layers]]
    type = "rainbow_wave"
    speed = 1.0
    zones = ["wasd"]
    blend = "add"

# Hand-written and outside the UI's range: it loads, so it must not block saves.
[profiles.legacy]
  [[profiles.legacy.layers]]
    type = "rainbow_wave"
    speed = 9.0
)";

json::Value layer(const std::string& type, json::Object params) {
    Value l;
    l["type"] = Value(type);
    l["params"] = Value(std::move(params));
    l["zones"] = Value(json::Array{});
    l["keys"] = Value(json::Array{});
    l["blend"] = Value("normal");
    l["opacity"] = Value(1.0);
    l["enabled"] = Value(true);
    return l;
}

void testConfigModel(const ConfigLoader& loader, const fs::path& dir, const KeyboardModel& keyboard) {
    using namespace configmodel;
    const std::string cfg = (dir / "config.toml").string();
    auto schemas = [&](const std::string& type) -> const EffectSchema* {
        static std::map<std::string, EffectSchema> cache;
        auto it = cache.find(type);
        if (it == cache.end()) {
            try {
                it = cache.emplace(type, loader.registry().create(type)->describe()).first;
            } catch (...) {
                return nullptr;
            }
        }
        return &it->second;
    };

    // A hand-written profiles.d file is merged; a managed one wins over it.
    write(dir / "profiles.d/extra.toml", "[profiles.extra]\n  [[profiles.extra.layers]]\n    type = \"static_color\"\n    color = \"#00ff00\"\n");
    std::set<std::string> managed;
    LoadOptions opts;
    opts.managed_profiles = &managed;
    Value model = toModel(*loadMerged(cfg, {}, opts), managed);
    check(model["profiles"].has("extra"), "profiles.d/*.toml is merged");
    check(model["profiles"]["extra"]["source"].str() == "config", "hand-written profiles.d files count as config");
    check(model["mappings"]["Code"]["shortcut"].str() == "code", "table mappings keep their shortcut");
    check(model["profiles"]["busy"]["layers"].array()[1]["blend"].str() == "add", "blend is read");

    const Value base = toModel(*loadMerged(cfg, {}, LoadOptions{false, nullptr}));
    check(planSave(model, base, cfg, schemas).files.empty(), "an unchanged config saves nothing");

    // Edit: change a profile, add one, delete one from config.toml, remap.
    Value draft = model;
    draft["profiles"]["calm"]["layers"].array()[0]["params"]["color"] = Value("#202020");
    Value fresh;
    fresh["layers"].push(layer("smoke", {{"speed", Value(0.5)}, {"octaves", Value(3.0)}}));
    draft["profiles"]["fresh"] = fresh;
    draft["profiles"].object().erase("busy");
    draft["mappings"].object().erase("Code");
    draft["mappings"]["kitty"]["profile"] = Value("fresh");
    draft["zones"]["wasd"].push(Value("Q"));

    const auto issues = checkModel(draft, schemas, keyboard);
    check(std::none_of(issues.begin(), issues.end(), [](const Issue& i) {
              return !i.warning && i.path.rfind("profiles.legacy", 0) != 0;
          }), "the edited draft checks clean");

    const SavePlan plan = planSave(draft, base, cfg, schemas);
    check(plan.files.count("calm.toml") && plan.files.count("fresh.toml"), "changed and new profiles get a file each");
    check(!plan.files.count("busy.toml") && !plan.files.count("extra.toml"), "untouched profiles get no file");
    const std::string settings = plan.files.count(kSettingsFile) ? *plan.files.at(kSettingsFile) : "";
    check(settings.find("profiles = [\"busy\"]") != std::string::npos, "a deleted config.toml profile goes in [remove]");
    check(settings.find("mappings = [\"Code\"]") != std::string::npos, "a deleted mapping goes in [remove]");
    check(settings.find("kitty = { profile = \"fresh\" }") != std::string::npos, "a changed mapping is written");
    check(settings.find("wasd = [") != std::string::npos && settings.find("arrows") == std::string::npos,
          "only changed zones are written");
    check(plan.files.at("fresh.toml")->find("octaves = 3\n") != std::string::npos, "int settings are written as integers");
    check(plan.files.at("fresh.toml")->find("speed = 0.5") != std::string::npos, "float settings keep their value");

    // The loader accepts the plan before anything is written...
    bool loads = true;
    try {
        (void)loader.loadFromFile(cfg, plan.files);
    } catch (const std::exception& ex) {
        loads = false;
        std::cout << "      " << ex.what() << '\n';
    }
    check(loads, "the real loader accepts the planned files");

    const std::string before = [&] { std::ifstream in(cfg); std::stringstream ss; ss << in.rdbuf(); return ss.str(); }();
    check(applyPlan(plan, cfg).empty(), "the plan is written");
    const std::string after = [&] { std::ifstream in(cfg); std::stringstream ss; ss << in.rdbuf(); return ss.str(); }();
    check(before == after, "config.toml is never rewritten");

    managed.clear();
    const Value reloaded = toModel(*loadMerged(cfg, {}, opts), managed);
    check(normalizeProfile(reloaded["profiles"]["calm"]) == normalizeProfile(draft["profiles"]["calm"]), "a saved change reads back");
    check(reloaded["profiles"].has("fresh") && reloaded["profiles"]["fresh"]["source"].str() == "ui", "a new profile reads back as the UI's");
    check(!reloaded["profiles"].has("busy"), "a deleted profile stays deleted");
    check(!reloaded["mappings"].has("Code") && reloaded["mappings"]["kitty"]["profile"].str() == "fresh", "mappings read back");
    check(planSave(reloaded, base, cfg, schemas).files.empty(), "saving again changes nothing");

    // Putting a profile back the way config.toml has it deletes its file.
    Value undo = reloaded;
    undo["profiles"]["calm"] = model["profiles"]["calm"];
    const SavePlan back = planSave(undo, base, cfg, schemas);
    check(back.files.count("calm.toml") && !back.files.at("calm.toml"), "a profile back at its config.toml state loses its file");

    // A hand-written file is never deleted by a plan.
    SavePlan bad;
    bad.files["extra.toml"] = std::nullopt;
    (void)applyPlan(bad, cfg);
    check(fs::exists(dir / "profiles.d/extra.toml"), "files the UI did not write are never deleted");

    // Checks.
    Value broken = reloaded;
    auto& l0 = broken["profiles"]["calm"]["layers"].array()[0]["params"];
    l0["color"] = Value("#12345");
    broken["profiles"]["fresh"]["layers"].array()[0]["params"]["speed"] = Value(50.0);
    broken["profiles"]["fresh"]["layers"].array()[0]["params"]["sparkle"] = Value(1.0);
    broken["profiles"]["fresh"]["layers"].array()[0]["zones"].push(Value("nope"));
    broken["profiles"]["fresh"]["layers"].array()[0]["keys"].push(Value("NotAKey"));
    broken["mappings"]["zen"]["profile"] = Value("ghost");
    const auto found = checkModel(broken, schemas, keyboard);
    auto has = [&](const std::string& path, bool warning) {
        return std::any_of(found.begin(), found.end(), [&](const Issue& i) { return i.path == path && i.warning == warning; });
    };
    check(has("profiles.calm.layers.0.params.color", false), "a bad colour is an error");
    check(has("profiles.fresh.layers.0.params.speed", false), "an out-of-range number is an error");
    check(has("profiles.fresh.layers.0.params.sparkle", true), "an unknown setting is a warning (the loader ignores it)");
    check(has("profiles.fresh.layers.0.zones", false), "an unknown zone is an error");
    check(has("profiles.fresh.layers.0.keys", false), "a key not on the board is an error");
    check(has("mappings.zen", false), "a mapping to a missing profile is an error");

    // Export and import round-trip through TOML.
    const std::string toml = profileToToml("fresh", reloaded["profiles"]["fresh"], schemas, false);
    check(toml.find(kManagedMarker) == std::string::npos, "exports carry no managed marker");
    write(dir / "roundtrip.toml", toml);
    const Value back_in = toModel(*loadMerged((dir / "roundtrip.toml").string(), {}, LoadOptions{false, nullptr}));
    check(normalizeProfile(back_in["profiles"]["fresh"]) == normalizeProfile(reloaded["profiles"]["fresh"]), "export then import gives the same profile");

    // A disabled layer stays in the file but is not drawn.
    Value off = reloaded;
    off["profiles"]["calm"]["layers"].array()[0]["enabled"] = Value(false);
    const auto off_plan = planSave(off, base, cfg, schemas);
    check(off_plan.files.at("calm.toml")->find("enabled = false") != std::string::npos, "enabled = false is written");
    const RuntimeConfig loaded = loader.loadFromFile(cfg, off_plan.files);
    check(loaded.hypr->profile_draw_order.at("calm").empty(), "a disabled layer is not drawn");

    // [device] timing is tuned from the UI through the settings file.
    Value timed = reloaded;
    timed["device"]["transition_ms"] = Value(0.0);
    timed["device"]["frame_interval_ms"] = Value(50.0);
    const auto timed_plan = planSave(timed, base, cfg, schemas);
    const std::string timed_settings = timed_plan.files.count(kSettingsFile) ? timed_plan.files.at(kSettingsFile).value_or("") : "";
    check(timed_settings.find("[device]\n  frame_interval_ms = 50\n  transition_ms = 0\n") != std::string::npos,
          "changed [device] timing goes in the settings file");
    const RuntimeConfig timed_loaded = loader.loadFromFile(cfg, timed_plan.files);
    check(timed_loaded.transition_ms == 0 && timed_loaded.frame_interval.count() == 50, "the loader reads the timing override");
    check(timed_loaded.model.name() == "Test", "the rest of [device] still comes from config.toml");
    Value slow = timed;
    slow["device"]["transition_ms"] = Value(9000.0);
    const auto slow_issues = checkModel(slow, schemas, keyboard);
    check(std::any_of(slow_issues.begin(), slow_issues.end(), [](const Issue& i) { return i.path == "device.transition_ms" && !i.warning; }),
          "an out-of-range timing is an error");

    // LED correction and the other daemon settings save the same way.
    Value led = reloaded;
    led["device"]["color_balance"] = Value(json::Array{Value(1.0), Value(0.9), Value(0.7)});
    led["device"]["gamma"] = Value(2.0);
    led["chroma"]["mode"] = Value("layer");
    led["chroma"]["fill"] = Value("#202020");
    led["theme"]["enabled"] = Value(false);
    led["hypr"]["window_source"] = Value("niri");
    const auto led_plan = planSave(led, base, cfg, schemas);
    const std::string led_settings = led_plan.files.count(kSettingsFile) ? led_plan.files.at(kSettingsFile).value_or("") : "";
    check(led_settings.find("color_balance = [1.0, 0.9, 0.7]") != std::string::npos && led_settings.find("gamma = 2.0") != std::string::npos,
          "colour balance and gamma are written as TOML numbers");
    check(led_settings.find("[chroma]\n  mode = \"layer\"\n  fill = \"#202020\"") != std::string::npos &&
              led_settings.find("[theme]\n  enabled = false") != std::string::npos &&
              led_settings.find("[hypr]\n  window_source = \"niri\"") != std::string::npos,
          "chroma, theme and window settings are written section by section");
    const RuntimeConfig led_loaded = loader.loadFromFile(cfg, led_plan.files);
    check(std::abs(led_loaded.color_balance[2] - 0.7) < 1e-9 && std::abs(led_loaded.gamma - 2.0) < 1e-9,
          "the loader reads saved colour balance and gamma");
    check(led_loaded.chroma.mode == "layer" && led_loaded.warnings.empty(), "the loader reads the other settings cleanly");
    check(led_loaded.model.vendorId() == 1 && led_loaded.model.productId() == 2, "device identity still comes from config.toml");
    Value bad_led = led;
    bad_led["device"]["color_balance"] = Value(json::Array{Value(1.0), Value(0.9)});
    bad_led["device"]["gamma"] = Value(5.0);
    bad_led["chroma"]["fill"] = Value("purple");
    const auto led_issues = checkModel(bad_led, schemas, keyboard);
    auto errorAt = [&](const char* path) {
        return std::any_of(led_issues.begin(), led_issues.end(), [&](const Issue& i) { return i.path == path && !i.warning; });
    };
    check(errorAt("device.color_balance"), "a colour balance without three numbers is an error");
    check(errorAt("device.gamma"), "a gamma above 3 is an error");
    check(errorAt("chroma.fill"), "a Chroma fill that is not a choice or a colour is an error");
    check(reloaded.has("device_identity") && reloaded["device_identity"]["vendor_id"].asNumber() == 1,
          "device identity is shown for reference");
    check(led_settings.find("vendor_id") == std::string::npos, "device identity is never written");

    // A syntax error names the file and line.
    std::string message;
    try {
        (void)loader.loadFromFile(cfg, {{"zz.toml", "[profiles.x\n"}});
    } catch (const std::exception& ex) {
        message = ex.what();
    }
    check(message.find("profiles.d/zz.toml:1") != std::string::npos, "parse errors name the profiles.d file and line");
}

// --- Web server --------------------------------------------------------------

struct Http {
    WebServer& server;
    int port;
    std::string host;
    std::string response(const std::string& method, const std::string& target,
                         std::vector<std::string> headers = {}, const std::string& body = {}) {
        std::string req = method + " " + target + " HTTP/1.1\r\n";
        if (!host.empty()) req += "Host: " + host + "\r\n";
        for (const auto& h : headers) req += h + "\r\n";
        req += "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
        const auto r = server.handleForTest(req);
        std::string out = std::to_string(r.status) + "\n";
        for (const auto& [k, v] : r.headers) out += k + ": " + v + "\n";
        return out + "\n" + r.body;
    }
    int status(const std::string& method, const std::string& target, std::vector<std::string> headers = {},
               const std::string& body = {}) {
        return std::stoi(response(method, target, std::move(headers), body));
    }
};

std::string rawSocket(int port, const std::string& request) {
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<std::uint16_t>(port));
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        ::close(fd);
        return {};
    }
    ::send(fd, request.data(), request.size(), MSG_NOSIGNAL);
    std::string out;
    char buf[4096];
    timeval tv{2, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
    if (n > 0) out.assign(buf, static_cast<std::size_t>(n));
    ::close(fd);
    return out;
}

void testWebServer(const ConfigLoader& loader, const fs::path& dir) {
    const std::string cfg = (dir / "config.toml").string();
    Runtime runtime(loader.loadFromFile(cfg), cfg, loader);
    WebServer server(loader, cfg, 0, "secret-token-for-tests");
    check(server.start(), "the server binds a loopback port");
    server.attach(&runtime, {});
    const int port = server.port();
    const std::string self = "127.0.0.1:" + std::to_string(port);
    Http http{server, port, self};
    const std::string token = "X-Sinodragon-Token: secret-token-for-tests";
    const std::string cookie = "Cookie: other=1; sino_" + std::to_string(port) + "=secret-token-for-tests";
    const std::string json = "Content-Type: application/json";

    // DNS rebinding: a page on evil.example resolving to 127.0.0.1 sends its own Host.
    check(Http{server, port, "evil.example:" + std::to_string(port)}.status("GET", "/api/status", {token}) == 403, "a foreign Host is refused");
    check(Http{server, port, ""}.status("GET", "/api/status", {token}) == 403, "a missing Host is refused");
    check(Http{server, port, "127.0.0.1:1"}.status("GET", "/api/status", {token}) == 403, "a Host with another port is refused");
    check(Http{server, port, "localhost:" + std::to_string(port)}.status("GET", "/api/status", {token}) == 200, "localhost:<port> is accepted");

    // CSRF from another site.
    check(http.status("GET", "/api/status", {token, "Origin: https://evil.example"}) == 403, "a cross-origin Origin is refused");
    check(http.status("POST", "/api/command", {cookie, json, "Origin: null"}, R"({"command":"profile calm"})") == 403, "Origin: null is refused");
    check(http.status("GET", "/api/status", {token, "Origin: http://" + self}) == 200, "the server's own Origin is accepted");
    check(http.status("GET", "/api/status", {cookie, "Sec-Fetch-Site: cross-site"}) == 403, "Sec-Fetch-Site: cross-site is refused");

    // The token.
    check(http.status("GET", "/api/status") == 401, "the API needs the token");
    check(http.status("GET", "/api/status", {"X-Sinodragon-Token: wrong"}) == 401, "a wrong token is refused");
    check(http.status("GET", "/api/status", {"Cookie: sino_" + std::to_string(port) + "=secret-token-for-testz"}) == 401, "a wrong cookie is refused");
    check(http.status("GET", "/api/status", {cookie}) == 200, "the session cookie is accepted");
    const std::string locked = http.response("GET", "/");
    check(locked.rfind("401", 0) == 0 && locked.find("sinoctl ui") != std::string::npos, "the page without a token explains how to open it");
    check(http.status("GET", "/?token=nope") == 401, "a wrong token in the link is refused");
    const std::string opened = http.response("GET", "/?token=secret-token-for-tests");
    check(opened.rfind("200", 0) == 0, "the sinoctl ui link opens the page");
    check(opened.find("Set-Cookie: sino_" + std::to_string(port) + "=secret-token-for-tests; Path=/; HttpOnly; SameSite=Strict") != std::string::npos,
          "the link sets an HttpOnly, SameSite=Strict cookie");
    check(opened.find("Content-Security-Policy: default-src 'self'") != std::string::npos, "the page has a strict CSP");
    check(http.status("GET", "/app.js", {cookie}) == 200, "assets are served with the cookie");
    check(http.status("GET", "/app.js") == 401, "assets need the cookie too");

    // POSTs must be JSON (a cross-site form cannot send that) and some
    // commands are off limits.
    check(http.status("POST", "/api/command", {cookie, "Content-Type: text/plain"}, R"({"command":"status"})") == 415,
          "a non-JSON POST is refused");
    check(http.status("POST", "/api/command", {cookie, json}, R"({"command":"quit"})") == 403, "quit is not available to the page");
    check(!runtime.shouldQuit(), "the daemon did not quit");
    const std::string reply = http.response("POST", "/api/command", {cookie, json}, R"({"command":"profile calm"})");
    check(reply.find("Activated profile calm") != std::string::npos, "commands reach the runtime");

    // Effects and config.
    const Value effects = json::parse(http.response("GET", "/api/effects", {token}).substr(http.response("GET", "/api/effects", {token}).find("\n\n") + 2));
    check(effects.array().size() == 35, "/api/effects lists every effect");
    const auto body = [](const std::string& r) { return json::parse(r.substr(r.find("\n\n") + 2)); };
    const Value config = body(http.response("GET", "/api/config", {token}));
    check(config["profiles"].has("calm"), "/api/config returns the merged config");

    // Validation through the real loader, with paths and line numbers.
    Value bad = config;
    bad["profiles"]["calm"]["layers"].array()[0]["params"]["color"] = Value("red");
    Value req;
    req["config"] = bad;
    const Value v = body(http.response("POST", "/api/validate", {token, json}, req.dump()));
    check(!v["ok"].asBool() && v["issues"].array()[0]["path"].str() == "profiles.calm.layers.0.params.color",
          "/api/validate points at the bad setting");
    Value t;
    t["toml"] = Value("[[profiles.x.layers]]\n  type = \"smoke\"\n  speed = 99\n");
    const Value tv = body(http.response("POST", "/api/validate", {token, json}, t.dump()));
    check(!tv["ok"].asBool() && tv["issues"].array()[0]["line"].asNumber() == 3, "TOML problems carry their line number");
    t["toml"] = Value("[[profiles.x.layers]\n");
    const Value syntax = body(http.response("POST", "/api/validate", {token, json}, t.dump()));
    check(syntax["issues"].array()[0]["line"].asNumber() == 1, "a TOML syntax error carries its line number");
    Value same;
    same["config"] = config;
    const Value sv = body(http.response("POST", "/api/validate", {token, json}, same.dump()));
    bool legacy_warned = false;
    for (const auto& i : sv["issues"].array()) {
        legacy_warned = legacy_warned || (i["path"].str() == "profiles.legacy.layers.0.params.speed" && i["level"].str() == "warn");
    }
    check(sv["ok"].asBool() && legacy_warned, "a problem already on disk is a note, not a blocker");
    Value edited = config;
    edited["profiles"]["legacy"]["layers"].array()[0]["params"]["speed"] = Value(8.0);
    same["config"] = edited;
    check(!body(http.response("POST", "/api/validate", {token, json}, same.dump()))["ok"].asBool(),
          "changing it to another bad value blocks the save");
    Value saveReq;
    saveReq["config"] = bad;
    check(http.status("POST", "/api/save", {token, json}, saveReq.dump()) == 422, "an invalid config is never saved");

    // Live edit and off-screen preview.
    Value live;
    live["client"] = Value("t");
    live["profile"] = Value("calm");
    live["layers"].push(layer("static_color", {{"color", Value("#ff0000")}}));
    live["zones"] = config["zones"];
    check(http.status("POST", "/api/live", {token, json}, live.dump()) == 200, "a live edit is accepted");
    check(runtime.statusJson()["live_profile"].str() == "calm", "the runtime shows the live edit");
    live["layers"] = Value(json::Array{});
    live["layers"].push(layer("no_such_effect", {}));
    check(http.status("POST", "/api/live", {token, json}, live.dump()) == 422, "a live edit with an unknown effect is refused");
    Value clear;
    clear["clear"] = Value(true);
    http.status("POST", "/api/live", {token, json}, clear.dump());
    check(runtime.statusJson()["live_profile"].str().empty(), "a live edit can be cleared");

    // Wallpaper palettes: one per harmony, typed by the schema, repeatable by seed.
    Value palReq;
    palReq["effect"] = Value("liquid_plasma");
    palReq["seed"] = Value(42);
    const Value pal = body(http.response("POST", "/api/palettes", {token, json}, palReq.dump()));
    check(pal["seed"].asNumber() == 42 && pal["palettes"].array().size() == 6, "/api/palettes gives six harmonies for a seed");
    bool typed = false;
    for (const auto& p : pal["palettes"].array()) typed = typed || p["values"]["colors"].isArray();
    check(typed, "palette colour lists come back as arrays");
    check(body(http.response("POST", "/api/palettes", {token, json}, palReq.dump())) == pal, "the same seed gives the same palettes");
    check(body(http.response("GET", "/api/status", {token}))["theme"]["colors"].array().size() > 3, "status lists the wallpaper LED colours");

    // @tokens and theme = true check clean and render, live and off-screen.
    Value themed = config;
    themed["profiles"]["calm"]["layers"].array()[0]["params"]["color"] = Value("@accent");
    Value wall = layer("liquid_plasma", {{"theme", Value(true)}});
    themed["profiles"]["calm"]["layers"].push(wall);
    req["config"] = themed;
    const Value tv2 = body(http.response("POST", "/api/validate", {token, json}, req.dump()));
    check(tv2["ok"].asBool(), "@accent and theme = true pass the check");
    Value liveTok;
    liveTok["client"] = Value("t");
    liveTok["profile"] = Value("calm");
    liveTok["layers"] = themed["profiles"]["calm"]["layers"];
    liveTok["zones"] = config["zones"];
    check(http.status("POST", "/api/live", {token, json}, liveTok.dump()) == 200, "a live edit with @tokens renders");
    Value clearTok;
    clearTok["clear"] = Value(true);
    http.status("POST", "/api/live", {token, json}, clearTok.dump());
    Value badTheme = themed;
    badTheme["profiles"]["calm"]["layers"].array()[1]["params"]["theme"] = Value("sideways");
    req["config"] = badTheme;
    check(!body(http.response("POST", "/api/validate", {token, json}, req.dump()))["ok"].asBool(), "a bad theme value is an error");
    Value ghost = config;
    ghost["profiles"]["calm"]["layers"].array()[0]["params"]["color"] = Value("@nosuchcolour");
    req["config"] = ghost;
    const Value gv = body(http.response("POST", "/api/validate", {token, json}, req.dump()));
    bool noted = false;
    for (const auto& i : gv["issues"].array()) noted = noted || (i["level"].str() == "warn" && i["message"].str().find("@nosuchcolour") != std::string::npos);
    check(gv["ok"].asBool() && noted, "an unknown wallpaper colour is a note (the loader uses @accent)");

    // Live LED correction from the sliders, and the settings schema.
    check(http.status("POST", "/api/led", {token, json}, R"({"color_balance":[1,0.9,0.7],"gamma":2})") == 200,
          "colour balance and gamma apply live");
    check(http.status("POST", "/api/led", {token, json}, R"({"color_balance":[1,0.9],"gamma":2})") == 422,
          "a live colour balance needs three numbers");
    bool has_gamma = false;
    for (const auto& st : configmodel::settingsSchemaJson().array()) {
        has_gamma = has_gamma || (st["key"].str() == "gamma" && st["min"].asNumber() == 1 && st["max"].asNumber() == 3);
    }
    check(has_gamma, "the settings schema describes gamma with the loader's range");

    // A pretend keypress for previewing reactions reaches the key bus.
    const auto before_press = runtime.keyActivity()->latestSequence();
    const Value pressed = body(http.response("POST", "/api/test-press", {token, json}, R"({"key":"F"})"));
    check(pressed["key"].str() == "F" && runtime.keyActivity()->latestSequence() > before_press,
          "press to test records a keypress");

    // The real socket path applies the same checks, including the event stream.
    const std::string sock_evil = rawSocket(port, "GET /api/events HTTP/1.1\r\nHost: evil.example\r\nX-Sinodragon-Token: secret-token-for-tests\r\n\r\n");
    check(sock_evil.rfind("HTTP/1.1 403", 0) == 0, "the event stream checks Host too");
    const std::string sock_anon = rawSocket(port, "GET /api/events HTTP/1.1\r\nHost: " + self + "\r\n\r\n");
    check(sock_anon.rfind("HTTP/1.1 401", 0) == 0, "the event stream needs the token");
    const std::string sock_ok = rawSocket(port, "GET /api/events?client=x HTTP/1.1\r\nHost: " + self + "\r\n" + cookie + "\r\n\r\n");
    check(sock_ok.rfind("HTTP/1.1 200", 0) == 0 && sock_ok.find("text/event-stream") != std::string::npos, "the event stream opens with the cookie");

    server.detach();
    check(http.status("GET", "/api/status", {token}) == 503, "requests during a runtime restart get 503");
    server.stop();
}

}  // namespace

int main(int argc, char** argv) {
    const fs::path tests = argc > 1 ? argv[1] : "tests";
    const fs::path dir = fs::temp_directory_path() / ("sinodragon-ui-test-" + std::to_string(::getpid()));
    fs::remove_all(dir);
    fs::create_directories(dir);
    fs::copy_file(tests / ".." / "configs" / "example_layout.csv", dir / "layout.csv");
    write(dir / "config.toml", kConfig);

    const PresetRegistry registry = builtinPresets();
    ConfigLoader loader(registry);

    testSchemas(registry);
    const RuntimeConfig loaded = loader.loadFromFile((dir / "config.toml").string());
    testConfigModel(loader, dir, loaded.model);
    testWebServer(loader, dir);

    fs::remove_all(dir);
    std::cout << (failures == 0 ? "\nAll checks passed.\n" : "\n" + std::to_string(failures) + " check(s) failed.\n");
    return failures == 0 ? 0 : 1;
}
