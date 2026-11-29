#include "keyboard_configurator/config_loader.hpp"

#include "keyboard_configurator/theme.hpp"

// Use the system package or local include path
#define TOML_EXCEPTIONS 1
#include <toml++/toml.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

// Required for keycode parsing
#include <libevdev/libevdev.h>

#include "keyboard_configurator/hidapi_transport.hpp"
#include "keyboard_configurator/logging_transport.hpp"
#include "keyboard_configurator/preview_transport.hpp"

namespace kb::cfg {

namespace {

// --- Helper: String Trimming ---
std::string trim(const std::string& input) {
    auto begin = std::find_if_not(input.begin(), input.end(), [](unsigned char ch) {
        return std::isspace(ch) != 0;
    });
    auto end = std::find_if_not(input.rbegin(), input.rend(), [](unsigned char ch) {
        return std::isspace(ch) != 0;
    }).base();
    if (begin >= end) {
        return {};
    }
    return std::string(begin, end);
}

// --- Helper: Bridge TOML values to String ---
std::string tomlToString(const toml::node& node) {
    if (auto val = node.as_string()) return val->get();
    if (auto val = node.as_integer()) return std::to_string(val->get());
    if (auto val = node.as_floating_point()) return std::to_string(val->get());
    if (auto val = node.as_boolean()) return val->get() ? "true" : "false";
    
    if (auto arr = node.as_array()) {
        std::ostringstream oss;
        bool first = true;
        for (const auto& elem : *arr) {
            if (!first) oss << ",";
            oss << tomlToString(elem);
            first = false;
        }
        return oss.str();
    }
    return "";
}

// --- Helper: Layout Parsing ---
KeyboardModel::Layout readLayout(const std::filesystem::path& path) {
    std::ifstream in(path);
    if (!in) {
        throw std::runtime_error("Failed to open layout file: " + path.string());
    }

    KeyboardModel::Layout layout;
    std::string line;
    while (std::getline(in, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;
        
        // Strip inline comments
        auto hash_pos = line.find('#');
        if (hash_pos != std::string::npos) {
            line = trim(line.substr(0, hash_pos));
            if (line.empty()) continue;
        }

        KeyboardModel::LayoutRow row;
        std::istringstream line_stream(line);
        std::string token;
        while (std::getline(line_stream, token, ',')) {
            token = trim(token);
            if (!token.empty()) {
                row.push_back(token);
            }
        }
        if (!row.empty()) {
            layout.push_back(std::move(row));
        }
    }
    if (layout.empty()) throw std::runtime_error("Layout file is empty: " + path.string());
    return layout;
}

// --- Helper: Keycode Parsing ---
int parseKeycodeToken(const std::string& raw) {
    std::string token = trim(raw);
    if (token.empty()) return -1;
    std::string upper;
    upper.reserve(token.size());
    for (char ch : token) {
        upper.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(ch))));
    }
    if (upper == "NAN" || upper == "NONE") return -1;
    if (upper.rfind("KEY_", 0) == 0 || upper.rfind("BTN_", 0) == 0) {
        int code = libevdev_event_code_from_name(EV_KEY, upper.c_str());
        if (code >= 0) return code;
        throw std::runtime_error("Unknown keycode name: " + token);
    }
    try {
        return std::stoi(token);
    } catch (...) {
        throw std::runtime_error("Invalid keycode token: " + token);
    }
}

std::vector<int> readKeycodeCsv(const std::filesystem::path& path,
                                const KeyboardModel::Layout& layout) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("Failed to open keycode file: " + path.string());

    std::vector<int> out;
    std::string line;
    std::size_t row_index = 0;
    while (std::getline(in, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;
        if (row_index >= layout.size()) throw std::runtime_error("Keycode file too long");

        const auto& layout_row = layout[row_index];
        std::vector<int> row_codes;
        std::istringstream line_stream(line);
        std::string token;
        while (std::getline(line_stream, token, ',')) {
            row_codes.push_back(parseKeycodeToken(token));
        }
        if (row_codes.size() != layout_row.size()) {
            throw std::runtime_error("Keycode row size mismatch for row " + std::to_string(row_index));
        }
        out.insert(out.end(), row_codes.begin(), row_codes.end());
        ++row_index;
    }
    return out;
}

// --- Helper: Transport Factory ---
std::unique_ptr<DeviceTransport> createTransport(const std::string& id) {
    if (id == "logging") return std::make_unique<LoggingTransport>();
    if (id == "hidapi") return std::make_unique<HidapiTransport>();
    if (id == "preview") return std::make_unique<PreviewTransport>();
    throw std::runtime_error("Unsupported transport '" + id +
                             "' (expected hidapi, preview or logging)");
}

// --- Helper: Parse Modifiers ---
int parseModifierMask(const std::string& key) {
    int mask = 0;
    std::string token;
    std::istringstream iss(key);
    while (std::getline(iss, token, '_')) {
        std::string t = trim(token);
        std::transform(t.begin(), t.end(), t.begin(), ::tolower);
        if (t == "ctrl" || t == "control") mask |= 1;
        else if (t == "shift") mask |= 2;
        else if (t == "alt") mask |= 4;
        else if (t == "super" || t == "win" || t == "meta") mask |= 8;
    }
    return mask;
}

} // namespace

ConfigLoader::ConfigLoader(const PresetRegistry& registry) : registry_(registry) {}

RuntimeConfig ConfigLoader::loadFromFile(const std::string& path,
                                         const configmodel::FileOverrides& overrides) const {
    const auto file_path = std::filesystem::absolute(path);
    const auto root_dir = file_path.parent_path();

    // config.toml with profiles.d merged over it. Parse errors name the file,
    // line and column.
    const toml::table tbl = *configmodel::loadMerged(path, overrides);
    std::vector<std::string> warnings;
    auto warn = [&warnings](const std::string& message) {
        std::cerr << "Warning: " << message << '\n';
        warnings.push_back(message);
    };

    auto device = tbl["device"];
    if (!device) throw std::runtime_error("Missing [device] section");

    std::string name = device["name"].value_or("Unknown Device");
    uint16_t vid = device["vendor_id"].value_or(0);
    uint16_t pid = device["product_id"].value_or(0);
    
    std::vector<uint8_t> header;
    if (auto arr = device["packet_header"].as_array()) {
        for (auto& byte : *arr) header.push_back(static_cast<uint8_t>(byte.value_or(0)));
    }

    size_t pkt_len = device["packet_length"].value_or(0);
    uint32_t fps = device["frame_interval_ms"].value_or(33);
    int brightness = device["brightness"].value_or(100);
    bool config_watch_mode = device["config_watch_mode"].value_or(false);
    auto preview_transpose = device["preview_transpose"].value<bool>();
    std::string transport = forced_transport_.empty()
                                ? device["transport"].value_or(std::string{"hidapi"})
                                : forced_transport_;
    
    std::filesystem::path layout_path = root_dir / device["layout"].value_or("");
    std::filesystem::path keycodes_path = root_dir / device["keycodes"].value_or("");

    // Load Helpers
    auto layout = readLayout(layout_path); 
    
    RuntimeConfig config{
        KeyboardModel(name, vid, pid, header, pkt_len, layout, std::nullopt, std::nullopt),
        createTransport(transport),
        {}, {},
        std::chrono::milliseconds(fps),
        std::nullopt, std::nullopt,
        {}, {}
    };
    config.brightness = std::clamp(brightness, 0, 100);
    if (auto balance = device["color_balance"].as_array(); balance && balance->size() == 3) {
        for (std::size_t i = 0; i < 3; ++i) {
            config.color_balance[i] = std::clamp((*balance)[i].value_or(1.0), 0.0, 1.0);
        }
    } else if (device["color_balance"]) {
        warn("[device] color_balance must be three numbers, [red, green, blue], each 0-1.");
    }
    config.gamma = std::clamp(device["gamma"].value_or(1.0), 1.0, 3.0);
    config.transition_ms =
        std::clamp(static_cast<int>(device["transition_ms"].value_or(350)), 0, 5000);
    config.min_send_interval_ms =
        std::clamp(static_cast<int>(device["min_send_interval_ms"].value_or(33)), 0, 1000);
    config.reactive_frame_interval_ms =
        std::clamp(static_cast<int>(device["reactive_frame_interval_ms"].value_or(33)), 0, 1000);
    config.config_watch_mode = config_watch_mode;
    if (preview_transpose) {
        if (auto* preview = dynamic_cast<PreviewTransport*>(config.transport.get())) {
            preview->setTranspose(*preview_transpose);
        }
    }

    // With no `keycodes` key the path above is just the config's directory,
    // which exists -- so check for a file, or every board would get an empty
    // keycode map that still reports itself as present.
    if (device["keycodes"] && std::filesystem::is_regular_file(keycodes_path)) {
         config.model.setKeycodeMap(readKeycodeCsv(keycodes_path, layout));
    }

    const std::size_t key_count = config.model.keyCount();

    // Load Zones
    std::unordered_map<std::string, std::vector<std::string>> zone_map;
    if (auto zones = tbl["zones"].as_table()) {
        for (auto& [key, val] : *zones) {
            if (auto arr = val.as_array()) {
                for (auto& k : *arr) zone_map[std::string(key.str())].push_back(k.value_or(""));
            }
        }
    }

    // [chroma] comes first: its key map applies to every chroma layer, which
    // the profiles below may declare.
    ParameterMap chroma_params;
    if (auto chroma = tbl["chroma"].as_table()) {
        auto& cc = config.chroma;
        cc.listen = (*chroma)["enabled"].value_or(true);
        cc.mode = (*chroma)["mode"].value_or(std::string{"auto"});
        if (cc.mode != "auto" && cc.mode != "layer" && cc.mode != "off") {
            warn("[chroma] mode '" + cc.mode + "' is not auto, layer or off; using auto.");
            cc.mode = "auto";
        }
        const int port = (*chroma)["port"].value_or(54235);
        cc.port = (port > 0 && port < 65536) ? port : 54235;
        const double timeout = (*chroma)["timeout"].value_or(10.0);
        cc.timeout = std::chrono::milliseconds(
            static_cast<long long>(std::clamp(timeout, 1.0, 600.0) * 1000.0));
        if (auto fill = (*chroma)["fill"].value<std::string>()) {
            chroma_params["fill"] = *fill;
        }
        // [chroma.map] Label = "row,col" -- for keys the built-in table places
        // wrongly on an unusual board.
        if (auto map = (*chroma)["map"].as_table()) {
            std::string entries;
            for (auto& [label, cell] : *map) {
                if (!entries.empty()) entries += ';';
                entries += std::string(label.str()) + '=' + cell.value_or(std::string{});
            }
            chroma_params["map"] = entries;
        }
    }

    // --- [theme]: wallpaper colours --------------------------------------
    // Loaded up front so every effect below can use them. A missing or
    // unreadable file is a warning, not an error: @tokens then fall back to a
    // built-in palette, so a themed config always loads.
    Theme theme = Theme::fallback();
    if (tbl["theme"]["enabled"].value_or(true)) {
        // An empty source means "find it", like no source at all.
        if (auto source = tbl["theme"]["source"].value<std::string>(); source && !source->empty()) {
            std::string error;
            if (auto loaded = Theme::fromFile(*source, &error)) {
                theme = std::move(*loaded);
            } else {
                warn("[theme] " + error + "; using the built-in colours.");
            }
        } else {
            for (const auto& candidate : Theme::candidatePaths()) {
                if (!std::filesystem::exists(candidate)) continue;
                std::string error;
                if (auto loaded = Theme::fromFile(candidate, &error)) {
                    theme = std::move(*loaded);
                    break;
                }
            }
        }
    }
    bool theme_used = false;

    // `theme = true` (or "tertiary" to lead with the other hue) fills in the
    // effect's colours from the theme; anything the layer sets itself wins.
    // Then any `@name` in any setting becomes that theme colour.
    auto applyTheme = [&](const std::string& type, ParameterMap& params) {
        if (auto it = params.find("theme"); it != params.end()) {
            std::string mode = it->second;
            std::transform(mode.begin(), mode.end(), mode.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            params.erase(it);
            if (mode != "false" && mode != "0" && mode != "off" && mode != "none") {
                for (const auto& [key, value] : Theme::recipe(type, mode)) {
                    params.emplace(key, value);
                }
                theme_used = true;
            }
        }
        for (auto& [key, value] : params) {
            if (!Theme::hasToken(value)) continue;
            std::vector<std::string> unknown;
            value = theme.resolve(value, &unknown);
            theme_used = true;
            for (const auto& name : unknown) {
                warn("Effect '" + type + "', " + key + ": no theme colour '@" + name +
                     "'; using @accent. `sinoctl theme` lists them.");
            }
        }
    };

    auto createPreset = [&](const std::string& type,
                            ParameterMap params,
                            LayerStyle style = LayerStyle{}) -> std::optional<std::size_t> {
        applyTheme(type, params);
        if (type == "chroma") {
            // A layer's own settings win; anything it leaves out comes from [chroma].
            for (const auto& [key, value] : chroma_params) {
                params.emplace(key, value);
            }
        }
        auto preset = registry_.create(type);
        if (!preset) {
            warn("Unknown preset type '" + type + "'.");
            return std::nullopt;
        }
        try {
            preset->configure(params);
        } catch (const std::exception& ex) {
            throw std::runtime_error("Effect '" + type + "': " + ex.what());
        }
        config.presets.push_back(std::move(preset));
        config.preset_parameters.push_back(std::move(params));
        config.preset_masks.emplace_back(key_count, true);
        config.preset_enabled.push_back(false);
        config.preset_styles.push_back(style);
        return config.presets.size() - 1;
    };

    // opacity and blend describe how a layer composites, not what it draws, so
    // they are pulled out of the table before the rest becomes effect parameters.
    auto readLayerStyle = [&warn](const toml::table& layer_tbl, const std::string& profile_id) {
        LayerStyle style;
        if (auto node = layer_tbl.get("opacity")) {
            style.opacity = std::clamp(node->value_or(1.0), 0.0, 1.0);
        }
        if (auto node = layer_tbl.get("blend")) {
            const std::string name = node->value_or(std::string("normal"));
            bool ok = false;
            style.blend = parseBlendMode(name, &ok);
            if (!ok) {
                warn("Profile '" + profile_id + "' uses unknown blend mode '" + name +
                     "'; using normal.");
            }
        }
        return style;
    };

    // Load Hypr/Profiles
    if (auto hypr_node = tbl["hypr"]) {
        HyprConfig hcfg;
        hcfg.enabled = hypr_node["enabled"].value_or(false);
        hcfg.events_socket = hypr_node["events_socket"].value_or(std::string{});
        hcfg.window_source = hypr_node["window_source"].value_or(std::string{"auto"});
        
        auto growProfileMasks = [&](std::size_t idx) {
            for (auto& [_, masks] : hcfg.profile_masks) {
                if (masks.size() <= idx) {
                    masks.resize(idx + 1, std::vector<bool>(key_count, true));
                }
            }
        };

        hcfg.shortcuts_overlay_preset_index = -1;
        if (auto overlay_tbl = hypr_node["shortcuts_overlay_effect"].as_table()) {
            std::string overlay_type = "static_color";
            if (auto type_node = overlay_tbl->get("type")) {
                overlay_type = type_node->value_or("static_color");
            }
            ParameterMap overlay_params;
            for (auto& [k, v] : *overlay_tbl) {
                if (k.str() == "type") continue;
                overlay_params[std::string(k.str())] = tomlToString(v);
            }
            if (auto overlay_idx = createPreset(overlay_type, std::move(overlay_params))) {
                growProfileMasks(*overlay_idx);
                hcfg.shortcuts_overlay_preset_index = static_cast<int>(*overlay_idx);
            }
        }

        if (auto apps = tbl["apps"].as_table()) {
            hcfg.default_profile = (*apps)["default_profile"].value_or("default");
            hcfg.default_shortcut = (*apps)["default_shortcut"].value_or("default");
            // [[apps.title_rules]] -- an ordered list, because "first match
            // wins" needs an order and a TOML table has none.
            if (auto rules = (*apps)["title_rules"].as_array()) {
                for (auto& rule_node : *rules) {
                    const toml::table* rule = rule_node.as_table();
                    if (rule == nullptr) continue;
                    TitleRule parsed;
                    parsed.contains = (*rule)["contains"].value_or(std::string{});
                    parsed.window_class = (*rule)["class"].value_or(std::string{});
                    parsed.profile = (*rule)["profile"].value_or(std::string{});
                    parsed.shortcut = (*rule)["shortcut"].value_or(std::string{});
                    if ((parsed.contains.empty() && parsed.window_class.empty()) ||
                        (parsed.profile.empty() && parsed.shortcut.empty())) {
                        warn("[[apps.title_rules]] entry needs 'contains' or 'class' (a name or a "
                             "glob such as \"*.exe\"), and a 'profile' or 'shortcut'; skipping.");
                        continue;
                    }
                    hcfg.title_rules.push_back(std::move(parsed));
                }
            }

            if (auto maps = (*apps)["mappings"].as_table()) {
                 for (auto& [cls, prof] : *maps) {
                     // Check if it's a simple string or a table
                     if (auto prof_str = prof.as_string()) {
                        hcfg.class_to_profile[std::string(cls.str())] = prof_str->get();
                     } else if (auto prof_tbl = prof.as_table()) {
                         // Handle table format: "zen" = { shortcut = "zen" }
                         if (auto s = prof_tbl->get("shortcut")) {
                             hcfg.class_to_shortcut[std::string(cls.str())] = s->value_or("");
                         }
                         if (auto p = prof_tbl->get("profile")) {
                             hcfg.class_to_profile[std::string(cls.str())] = p->value_or("");
                         }
                     }
                 }
            }
        }

        // Load Profiles (Draw Order)
        if (auto profiles = tbl["profiles"].as_table()) {
            for (auto& [prof_name, prof_node] : *profiles) {
                std::string profile_id(prof_name.str());
                auto& draw_order = hcfg.profile_draw_order[profile_id];
                auto& profile_masks = hcfg.profile_masks[profile_id];

                auto applyZoneMask = [&](std::size_t target_idx, const toml::array& zones) {
                    for (auto& zn : zones) {
                        std::string zname = zn.value_or("");
                        auto zit = zone_map.find(zname);
                        if (zit == zone_map.end()) continue;
                        for (const auto& klabel : zit->second) {
                            if (auto idx = config.model.indexForKey(klabel)) {
                                profile_masks[target_idx][*idx] = true;
                            }
                        }
                    }
                };

                auto applyKeyMask = [&](std::size_t target_idx, const toml::array& keys) {
                    for (auto& kn : keys) {
                        if (auto idx = config.model.indexForKey(kn.value_or(""))) {
                            profile_masks[target_idx][*idx] = true;
                        }
                    }
                };

                auto parseInlineEffect = [&](const toml::table& layer_tbl)
                        -> std::optional<std::pair<std::string, ParameterMap>> {
                    const toml::table* effect_tbl = nullptr;
                    bool effect_is_layer = false;
                    if (auto effect_node = layer_tbl.get("effect")) {
                        effect_tbl = effect_node->as_table();
                    } else if (layer_tbl.contains("type")) {
                        effect_tbl = &layer_tbl;
                        effect_is_layer = true;
                    }
                    if (!effect_tbl) {
                        return std::nullopt;
                    }

                    std::string type = "static_color";
                    if (auto type_node = effect_tbl->get("type")) {
                        type = type_node->value_or("static_color");
                    }
                    ParameterMap params;
                    for (auto& [ekey, eval] : *effect_tbl) {
                        std::string key = std::string(ekey.str());
                        if (key == "type" || key == "name") continue;
                        if (effect_is_layer && (key == "zones" || key == "keys" || key == "effect" || key == "enabled" ||
                                                key == "opacity" || key == "blend")) {
                            continue;
                        }
                        params[key] = tomlToString(eval);
                    }
                    return std::make_pair(type, std::move(params));
                };

                if (auto layers_node = prof_node.as_table()->get("layers")) {
                    if (auto layers = layers_node->as_array()) {
                        for (auto& layer_node : *layers) {
                            const toml::table* layer_tbl = layer_node.as_table();
                            if (!layer_tbl) continue;

                            // enabled = false keeps a layer in the file (the
                            // configurator's eye toggle) without drawing it.
                            if (!(*layer_tbl)["enabled"].value_or(true)) {
                                continue;
                            }
                            auto inline_effect = parseInlineEffect(*layer_tbl);
                            if (!inline_effect) {
                                warn("Profile '" + profile_id + "' has a layer without an effect definition.");
                                continue;
                            }

                            std::optional<std::size_t> preset_idx_opt;
                            try {
                                preset_idx_opt = createPreset(inline_effect->first,
                                                              std::move(inline_effect->second),
                                                              readLayerStyle(*layer_tbl, profile_id));
                            } catch (const std::exception& ex) {
                                const auto& src = layer_tbl->source();
                                std::string where = "Profile '" + profile_id + "'";
                                if (src.path) {
                                    where += " (" + *src.path + ":" + std::to_string(src.begin.line) + ")";
                                }
                                throw std::runtime_error(where + ": " + ex.what());
                            }
                            if (!preset_idx_opt) {
                                continue;
                            }

                            std::size_t preset_idx = *preset_idx_opt;
                            growProfileMasks(preset_idx);
                            draw_order.push_back(preset_idx);

                            if (profile_masks.size() <= preset_idx) {
                                profile_masks.resize(preset_idx + 1, std::vector<bool>(key_count, true));
                            }

                            auto& mask = profile_masks[preset_idx];
                            mask.assign(key_count, true);

                            bool has_zones = layer_tbl->contains("zones");
                            bool has_keys = layer_tbl->contains("keys");

                            if (has_zones || has_keys) {
                                std::fill(mask.begin(), mask.end(), false);

                                if (has_zones) {
                                    if (auto zones = layer_tbl->get("zones")) {
                                        if (auto zarr = zones->as_array()) {
                                            applyZoneMask(preset_idx, *zarr);
                                        }
                                    }
                                }

                                if (has_keys) {
                                    if (auto keys = layer_tbl->get("keys")) {
                                        if (auto karr = keys->as_array()) {
                                            applyKeyMask(preset_idx, *karr);
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }

        // Load Shortcuts Definitions
        if (auto shortcuts = tbl["shortcuts"].as_table()) {
            for (auto& [sc_name, sc_node] : *shortcuts) {
                std::string id(sc_name.str());
                ShortcutProfileConfig sc_cfg;
                
                if (auto tbl = sc_node.as_table()) {
                    sc_cfg.color = (*tbl)["color"].value_or("");
                    
                    for (auto& [mod_key, keys_node] : *tbl) {
                        std::string mod_str(mod_key.str());
                        if (mod_str == "color") continue;
                        
                        int mask = parseModifierMask(mod_str);
                        std::vector<std::string> key_list;
                        if (auto arr = keys_node.as_array()) {
                            for (auto& k : *arr) key_list.push_back(k.value_or(""));
                        }
                        sc_cfg.combos[mask] = key_list;
                    }
                }
                hcfg.shortcuts[id] = std::move(sc_cfg);
            }
        }

        config.hypr = std::move(hcfg);
    }

    // The layer auto mode switches to. Appended after everything else so it
    // never shifts the index of a layer a profile refers to.
    if (config.chroma.listen) {
        if (auto index = createPreset("chroma", ParameterMap{})) {
            config.chroma.preset_index = static_cast<int>(*index);
        }
    }

    if (auto ui = tbl["ui"].as_table()) {
        config.ui.enabled = (*ui)["enabled"].value_or(true);
        const int port = (*ui)["port"].value_or(54236);
        config.ui.port = (port > 0 && port < 65536) ? port : 54236;
    }

    // [night]
    if (auto night = tbl["night"].as_table()) {
        config.night.mode = (*night)["mode"].value_or(std::string{"off"});
        if (config.night.mode != "off" && config.night.mode != "auto" && config.night.mode != "on") {
            warn("[night] mode must be off, auto or on; using off.");
            config.night.mode = "off";
        }
        config.night.temperature = (*night)["temperature"].value_or(3200.0);
        config.night.dim = (*night)["dim"].value_or(0.8);
        config.night.fade_minutes = (*night)["fade_minutes"].value_or(45.0);
        if (auto lat = (*night)["latitude"].value<double>()) config.night.latitude = *lat;
        if (auto lon = (*night)["longitude"].value<double>()) config.night.longitude = *lon;
    }
    // [indicators]
    if (auto ind = tbl["indicators"].as_table()) {
        auto colour = [&](const char* key, RgbColor fallback) {
            std::string text = (*ind)[key].value_or(std::string{});
            return text.empty() ? fallback : color::hex(theme.resolve(text), fallback);
        };
        const std::string caps = (*ind)["caps_lock"].value_or(std::string{"#FFFFFF"});
        if (caps == "off" || caps == "false" || caps.empty()) {
            config.indicators.caps_lock.reset();
        } else {
            config.indicators.caps_lock = colour("caps_lock", RgbColor{255, 255, 255});
        }
        config.indicators.volume = (*ind)["volume"].value_or(true);
        config.indicators.volume_color = colour("volume_color", config.indicators.volume_color);
        if (auto keys = (*ind)["volume_keys"].as_array()) {
            config.indicators.volume_keys.clear();
            for (const auto& k : *keys) {
                if (auto label = k.value<std::string>()) config.indicators.volume_keys.push_back(*label);
            }
        }
    }

    config.theme_source = theme.source();
    config.theme_used = theme_used;
    config.theme_colors = theme.ledColors();
    config.theme = std::make_shared<Theme>(theme);
    config.warnings = std::move(warnings);
    return config;
}

// A rule's class: an exact name, or a case-insensitive glob when it has a
// `*` -- "*.exe" for Wine games, "steam_app_*" for Proton, whose class
// spelling varies by launcher.
bool windowClassMatches(const std::string& pattern, const std::string& window_class) {
    if (pattern.find('*') == std::string::npos) {
        return pattern == window_class;
    }
    auto lower = [](unsigned char c) { return static_cast<char>(std::tolower(c)); };
    std::size_t p = 0, s = 0, star = std::string::npos, mark = 0;
    while (s < window_class.size()) {
        if (p < pattern.size() && pattern[p] == '*') {
            star = p++;
            mark = s;
        } else if (p < pattern.size() && lower(pattern[p]) == lower(window_class[s])) {
            ++p;
            ++s;
        } else if (star != std::string::npos) {
            p = star + 1;
            s = ++mark;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '*') ++p;
    return p == pattern.size();
}


} // namespace kb::cfg
