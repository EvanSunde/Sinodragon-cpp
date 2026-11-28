#include "keyboard_configurator/config_model.hpp"

#define TOML_EXCEPTIONS 1
#include <toml++/toml.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <regex>
#include <sstream>
#include <stdexcept>

#include <unistd.h>

#include "keyboard_configurator/theme.hpp"

namespace kb::cfg::configmodel {

namespace fs = std::filesystem;
using json::Value;

namespace {

// The [device] keys the configurator edits, with the loader's defaults.
const std::pair<const char*, int> kDeviceTiming[] = {
    {"frame_interval_ms", 33},
    {"reactive_frame_interval_ms", 33},
    {"min_send_interval_ms", 33},
    {"transition_ms", 350},
    {"brightness", 100},
};

std::string readFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}

bool isManaged(const std::string& text) {
    return text.rfind(kManagedMarker, 0) == 0;
}

std::string describeError(const toml::parse_error& err) {
    std::ostringstream out;
    const auto& src = err.source();
    if (src.path) {
        out << *src.path;
    }
    out << ':' << src.begin.line << ':' << src.begin.column << ": " << err.description();
    return out.str();
}

toml::table parseText(const std::string& text, const std::string& source_name) {
    try {
        return toml::parse(text, source_name);
    } catch (const toml::parse_error& err) {
        throw std::runtime_error("TOML Parse Error: " + describeError(err));
    }
}

// A profile, zone, mapping or shortcut set from a later file replaces the
// whole entry; other tables merge member by member.
bool replacesWhole(const std::string& parent_path) {
    return parent_path == "profiles" || parent_path == "zones" || parent_path == "shortcuts" ||
           parent_path == "apps.mappings";
}

void deepMerge(toml::table& dst, const toml::table& src, const std::string& path) {
    for (const auto& [key, node] : src) {
        const std::string k(key.str());
        const std::string child_path = path.empty() ? k : path + "." + k;
        toml::node* existing = dst.get(k);
        if (existing != nullptr && existing->is_table() && node.is_table() && !replacesWhole(path)) {
            deepMerge(*existing->as_table(), *node.as_table(), child_path);
        } else {
            dst.insert_or_assign(k, node);
        }
    }
}

std::vector<std::string> stringList(const toml::node* node) {
    std::vector<std::string> out;
    if (node == nullptr) return out;
    if (const auto* arr = node->as_array()) {
        for (const auto& e : *arr) {
            if (auto s = e.value<std::string>()) out.push_back(*s);
        }
    }
    return out;
}

void applyRemovals(toml::table& merged, const toml::table& removals) {
    auto drop = [&](const char* list_key, toml::table* from) {
        if (from == nullptr) return;
        for (const auto& name : stringList(removals.get(list_key))) {
            from->erase(name);
        }
    };
    drop("profiles", merged["profiles"].as_table());
    drop("zones", merged["zones"].as_table());
    drop("shortcuts", merged["shortcuts"].as_table());
    if (auto* apps = merged["apps"].as_table()) {
        drop("mappings", (*apps)["mappings"].as_table());
    }
}

bool bareKey(const std::string& key) {
    return !key.empty() && std::all_of(key.begin(), key.end(), [](unsigned char c) {
        return std::isalnum(c) != 0 || c == '_' || c == '-';
    });
}

std::string tomlString(const std::string& text) {
    std::string out = "\"";
    for (unsigned char c : text) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\t': out += "\\t"; break;
            case '\r': out += "\\r"; break;
            default:
                if (c < 0x20 || c == 0x7F) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04X", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    return out + "\"";
}

std::string tomlKey(const std::string& key) {
    return bareKey(key) ? key : tomlString(key);
}

std::string formatNumber(double n, bool as_int) {
    if (as_int && std::floor(n) == n && std::fabs(n) < 9e15) {
        return std::to_string(static_cast<long long>(n));
    }
    char buf[40];
    std::snprintf(buf, sizeof(buf), "%.10g", n);
    std::string s = buf;
    if (s.find_first_of(".eEn") == std::string::npos) {
        s += ".0";  // keep it a TOML float
    }
    return s;
}

std::string tomlValue(const Value& v, const ParamSpec* spec = nullptr) {
    switch (v.type()) {
        case Value::Type::Bool: return v.asBool() ? "true" : "false";
        case Value::Type::Number: {
            const bool as_int = spec ? spec->type == ParamSpec::Type::Int
                                     : std::floor(v.asNumber()) == v.asNumber();
            return formatNumber(v.asNumber(), as_int);
        }
        case Value::Type::String: return tomlString(v.asString());
        case Value::Type::Array: {
            std::string out = "[";
            bool first = true;
            for (const auto& e : v.array()) {
                if (!first) out += ", ";
                first = false;
                out += tomlValue(e);
            }
            return out + "]";
        }
        case Value::Type::Object: {
            std::string out = "{ ";
            bool first = true;
            for (const auto& [k, e] : v.object()) {
                if (!first) out += ", ";
                first = false;
                out += tomlKey(k) + " = " + tomlValue(e);
            }
            return out + " }";
        }
        case Value::Type::Null: break;
    }
    return "\"\"";
}

Value fromToml(const toml::node& node) {
    if (auto s = node.as_string()) return Value(s->get());
    if (auto i = node.as_integer()) return Value(static_cast<double>(i->get()));
    if (auto f = node.as_floating_point()) return Value(f->get());
    if (auto b = node.as_boolean()) return Value(b->get());
    if (auto a = node.as_array()) {
        json::Array out;
        for (const auto& e : *a) out.push_back(fromToml(e));
        return Value(std::move(out));
    }
    if (auto t = node.as_table()) {
        json::Object out;
        for (const auto& [k, e] : *t) out[std::string(k.str())] = fromToml(e);
        return Value(std::move(out));
    }
    return Value(node.is_value() ? "" : "");
}

Value stringArray(const toml::node* node) {
    json::Array out;
    for (const auto& s : stringList(node)) out.push_back(Value(s));
    return Value(std::move(out));
}

int lineOf(const toml::node& node) {
    return static_cast<int>(node.source().begin.line);
}

Value layerFromToml(const toml::table& layer_tbl, const std::string& path, std::map<std::string, int>* lines) {
    // A layer is either a table with `type` and its settings, or a table with
    // an `effect = { type = ..., ... }` sub-table; see the loader.
    const toml::table* effect_tbl = &layer_tbl;
    bool effect_is_layer = true;
    if (auto e = layer_tbl.get("effect"); e != nullptr && e->is_table()) {
        effect_tbl = e->as_table();
        effect_is_layer = false;
    }
    Value layer;
    layer["type"] = Value((*effect_tbl)["type"].value_or(std::string("static_color")));
    json::Object params;
    for (const auto& [k, node] : *effect_tbl) {
        const std::string key(k.str());
        if (key == "type" || key == "name") continue;
        if (effect_is_layer && (key == "zones" || key == "keys" || key == "effect" || key == "opacity" ||
                                key == "blend" || key == "enabled")) {
            continue;
        }
        params[key] = fromToml(node);
        if (lines) (*lines)[path + ".params." + key] = lineOf(node);
    }
    layer["params"] = Value(std::move(params));
    layer["zones"] = stringArray(layer_tbl.get("zones"));
    layer["keys"] = stringArray(layer_tbl.get("keys"));
    layer["blend"] = Value(layer_tbl["blend"].value_or(std::string("normal")));
    layer["opacity"] = Value(layer_tbl["opacity"].value_or(1.0));
    layer["enabled"] = Value(layer_tbl["enabled"].value_or(true));
    if (auto name = layer_tbl["name"].value<std::string>()) layer["name"] = Value(*name);
    if (lines) {
        (*lines)[path] = lineOf(layer_tbl);
        for (const char* f : {"zones", "keys", "blend", "opacity", "type"}) {
            if (auto n = layer_tbl.get(f)) (*lines)[path + "." + f] = lineOf(*n);
        }
    }
    return layer;
}

const ParamSpec* findSpec(const EffectSchema* schema, const std::string& key) {
    if (schema == nullptr) return nullptr;
    for (const auto& p : schema->params) {
        if (p.key == key) return &p;
    }
    return nullptr;
}

bool writeAtomically(const fs::path& path, const std::string& content, std::string& error) {
    const fs::path tmp = path.string() + ".tmp-" + std::to_string(::getpid());
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) {
            error = "cannot write " + tmp.string();
            return false;
        }
        out << content;
        out.flush();
        if (!out) {
            error = "cannot write " + tmp.string();
            return false;
        }
    }
    std::error_code ec;
    fs::rename(tmp, path, ec);
    if (ec) {
        fs::remove(tmp, ec);
        error = "cannot replace " + path.string() + ": " + ec.message();
        return false;
    }
    return true;
}

// A colour setting takes #RRGGBB or a wallpaper colour like @accent.
const std::regex& hexColor() {
    static const std::regex re("^(#[0-9a-fA-F]{6}|@[A-Za-z0-9_]+)$");
    return re;
}

std::vector<std::string> listOf(const Value& v) {
    std::vector<std::string> out;
    if (v.isArray()) {
        for (const auto& e : v.array()) out.push_back(e.isString() ? e.asString() : e.dump());
    } else if (v.isString()) {
        std::stringstream ss(v.asString());
        std::string part;
        while (std::getline(ss, part, ',')) {
            const auto b = part.find_first_not_of(" \t");
            const auto e = part.find_last_not_of(" \t");
            if (b != std::string::npos) out.push_back(part.substr(b, e - b + 1));
        }
    }
    return out;
}

}  // namespace

fs::path profilesDir(const std::string& config_path) {
    return fs::absolute(config_path).parent_path() / "profiles.d";
}

std::vector<SourceFile> profileFiles(const std::string& config_path, const FileOverrides& overrides) {
    std::map<std::string, std::string> texts;
    const fs::path dir = profilesDir(config_path);
    std::error_code ec;
    if (fs::is_directory(dir, ec)) {
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
            if (!it->is_regular_file()) continue;
            const std::string name = it->path().filename().string();
            if (it->path().extension() != ".toml" || name.front() == '.') continue;
            texts[name] = readFile(it->path());
        }
    }
    for (const auto& [name, content] : overrides) {
        if (content) texts[name] = *content;
        else texts.erase(name);
    }
    std::vector<SourceFile> user, managed;
    for (auto& [name, text] : texts) {
        (isManaged(text) ? managed : user).push_back({name, text, isManaged(text)});
    }
    user.insert(user.end(), managed.begin(), managed.end());
    return user;
}

std::shared_ptr<toml::table> loadMerged(const std::string& config_path, const FileOverrides& overrides,
                                        LoadOptions options) {
    auto merged = std::make_shared<toml::table>();
    try {
        *merged = toml::parse_file(config_path);
    } catch (const toml::parse_error& err) {
        throw std::runtime_error("TOML Parse Error: " + describeError(err));
    }
    std::vector<toml::table> removals;
    for (const auto& file : profileFiles(config_path, overrides)) {
        if (file.managed && !options.include_managed) continue;
        toml::table tbl = parseText(file.text, "profiles.d/" + file.name);
        if (auto* rm = tbl["remove"].as_table()) {
            removals.push_back(*rm);
            tbl.erase("remove");
        }
        if (file.managed && options.managed_profiles != nullptr) {
            if (auto* profiles = tbl["profiles"].as_table()) {
                for (const auto& [name, _] : *profiles) options.managed_profiles->insert(std::string(name.str()));
            }
        }
        deepMerge(*merged, tbl, "");
    }
    for (const auto& rm : removals) {
        applyRemovals(*merged, rm);
        if (options.managed_profiles != nullptr) {
            for (const auto& name : stringList(rm.get("profiles"))) options.managed_profiles->erase(name);
        }
    }
    return merged;
}

Value toModel(const toml::table& merged, const std::set<std::string>& managed_profiles,
              std::map<std::string, int>* lines) {
    Value model;
    json::Object profiles;
    if (auto* tbl = merged["profiles"].as_table()) {
        for (const auto& [name_key, node] : *tbl) {
            const std::string name(name_key.str());
            const auto* prof = node.as_table();
            if (prof == nullptr) continue;
            Value profile;
            json::Array layers;
            if (auto* arr = (*prof)["layers"].as_array()) {
                std::size_t i = 0;
                for (const auto& layer_node : *arr) {
                    if (const auto* layer_tbl = layer_node.as_table()) {
                        layers.push_back(layerFromToml(
                            *layer_tbl, "profiles." + name + ".layers." + std::to_string(i), lines));
                        ++i;
                    }
                }
            }
            if (lines) (*lines)["profiles." + name] = lineOf(*prof);
            profile["layers"] = Value(std::move(layers));
            profile["source"] = Value(managed_profiles.count(name) ? "ui" : "config");
            profiles[name] = profile;
        }
    }
    model["profiles"] = Value(std::move(profiles));

    json::Object zones;
    if (auto* tbl = merged["zones"].as_table()) {
        for (const auto& [k, node] : *tbl) zones[std::string(k.str())] = stringArray(&node);
    }
    model["zones"] = Value(std::move(zones));

    json::Object mappings;
    json::Array rules;
    std::string default_profile = "default";
    std::string default_shortcut = "default";
    if (auto* apps = merged["apps"].as_table()) {
        default_profile = (*apps)["default_profile"].value_or(default_profile);
        default_shortcut = (*apps)["default_shortcut"].value_or(default_shortcut);
        if (auto* maps = (*apps)["mappings"].as_table()) {
            for (const auto& [k, node] : *maps) {
                Value m;
                if (auto s = node.value<std::string>()) {
                    if (!s->empty()) m["profile"] = Value(*s);
                } else if (auto* t = node.as_table()) {
                    if (auto p = (*t)["profile"].value<std::string>(); p && !p->empty()) m["profile"] = Value(*p);
                    if (auto p = (*t)["shortcut"].value<std::string>(); p && !p->empty()) m["shortcut"] = Value(*p);
                }
                if (m.isObject()) mappings[std::string(k.str())] = m;
            }
        }
        if (auto* arr = (*apps)["title_rules"].as_array()) {
            for (const auto& node : *arr) {
                const auto* r = node.as_table();
                if (r == nullptr) continue;
                Value rule;
                rule["contains"] = Value((*r)["contains"].value_or(std::string{}));
                rule["class"] = Value((*r)["class"].value_or(std::string{}));
                rule["profile"] = Value((*r)["profile"].value_or(std::string{}));
                rule["shortcut"] = Value((*r)["shortcut"].value_or(std::string{}));
                rules.push_back(rule);
            }
        }
    }
    model["mappings"] = Value(std::move(mappings));
    model["title_rules"] = Value(std::move(rules));
    model["default_profile"] = Value(default_profile);
    model["default_shortcut"] = Value(default_shortcut);

    // [device] timing, which the configurator can tune. The rest of [device]
    // describes the hardware and stays in config.toml.
    Value device;
    const auto* dev = merged["device"].as_table();
    auto devInt = [&](const char* key, int fallback) {
        return Value(dev != nullptr ? (*dev)[key].value_or(fallback) : fallback);
    };
    for (const auto& [key, fallback] : kDeviceTiming) device[key] = devInt(key, fallback);
    model["device"] = device;

    json::Object shortcuts;
    if (auto* tbl = merged["shortcuts"].as_table()) {
        for (const auto& [k, node] : *tbl) {
            const auto* set = node.as_table();
            if (set == nullptr) continue;
            Value sc;
            sc["color"] = Value((*set)["color"].value_or(std::string{}));
            json::Object combos;
            for (const auto& [mods, keys] : *set) {
                if (mods.str() == "color") continue;
                combos[std::string(mods.str())] = stringArray(&keys);
            }
            sc["combos"] = Value(std::move(combos));
            shortcuts[std::string(k.str())] = sc;
        }
    }
    model["shortcuts"] = Value(std::move(shortcuts));
    return model;
}

Value normalizeProfile(const Value& profile) {
    Value out;
    json::Array layers;
    for (const auto& l : profile["layers"].array()) {
        Value layer;
        layer["type"] = Value(l["type"].str("static_color"));
        Value params = l["params"].isObject() ? l["params"] : Value(json::Object{});
        // Null means "unset" in the UI; drop it.
        for (auto it = params.object().begin(); it != params.object().end();) {
            it = it->second.isNull() ? params.object().erase(it) : std::next(it);
        }
        layer["params"] = params;
        layer["zones"] = l["zones"].isArray() ? l["zones"] : Value(json::Array{});
        layer["keys"] = l["keys"].isArray() ? l["keys"] : Value(json::Array{});
        layer["blend"] = Value(l["blend"].str("normal"));
        layer["opacity"] = Value(l["opacity"].asNumber(1.0));
        layer["enabled"] = Value(l["enabled"].asBool(true));
        if (l["name"].isString() && !l["name"].asString().empty()) layer["name"] = l["name"];
        layers.push_back(layer);
    }
    out["layers"] = Value(std::move(layers));
    return out;
}

std::string profileToToml(const std::string& name, const Value& profile, const SchemaLookup& schemas,
                          bool managed) {
    std::ostringstream out;
    if (managed) {
        out << kManagedMarker << ".\n"
            << "# Saved from `sinoctl ui`. Edit it there, or by hand; delete the file to fall\n"
            << "# back to the profile of the same name in config.toml, if there is one.\n\n";
    }
    const Value p = normalizeProfile(profile);
    const std::string head = "profiles." + tomlKey(name);
    if (p["layers"].array().empty()) {
        out << '[' << head << "]\n  layers = []\n";
        return out.str();
    }
    bool first = true;
    for (const auto& l : p["layers"].array()) {
        if (!first) out << '\n';
        first = false;
        out << "[[" << head << ".layers]]\n";
        if (l["name"].isString()) out << "  name = " << tomlString(l["name"].asString()) << '\n';
        out << "  type = " << tomlString(l["type"].asString()) << '\n';
        if (!l["enabled"].asBool(true)) out << "  enabled = false\n";
        if (!l["zones"].array().empty()) out << "  zones = " << tomlValue(l["zones"]) << '\n';
        if (!l["keys"].array().empty()) out << "  keys = " << tomlValue(l["keys"]) << '\n';
        if (l["blend"].asString() != "normal") out << "  blend = " << tomlString(l["blend"].asString()) << '\n';
        if (l["opacity"].asNumber(1.0) != 1.0) out << "  opacity = " << formatNumber(l["opacity"].asNumber(), false) << '\n';
        const EffectSchema* schema = schemas ? schemas(l["type"].asString()) : nullptr;
        const auto& params = l["params"].object();
        std::vector<std::string> order;
        if (schema) {
            for (const auto& spec : schema->params) {
                if (params.count(spec.key)) order.push_back(spec.key);
            }
        }
        for (const auto& [k, _] : params) {
            if (std::find(order.begin(), order.end(), k) == order.end()) order.push_back(k);
        }
        for (const auto& k : order) {
            out << "  " << tomlKey(k) << " = " << tomlValue(params.at(k), findSpec(schema, k)) << '\n';
        }
    }
    return out.str();
}

SavePlan planSave(const Value& draft, const Value& base, const std::string& config_path,
                  const SchemaLookup& schemas) {
    SavePlan plan;
    std::set<std::string> managed_on_disk;
    for (const auto& f : profileFiles(config_path)) {
        if (f.managed) managed_on_disk.insert(f.name);
    }

    // Profiles: one file each for those that differ from the hand-written base.
    std::set<std::string> keep;
    for (const auto& [name, prof] : draft["profiles"].object()) {
        const Value& base_prof = base["profiles"][name];
        if (base_prof.isObject() && normalizeProfile(base_prof) == normalizeProfile(prof)) {
            continue;
        }
        const std::string file = name + ".toml";
        const std::string text = profileToToml(name, prof, schemas, true);
        keep.insert(file);
        auto existing = profileFiles(config_path);
        const auto it = std::find_if(existing.begin(), existing.end(), [&](const SourceFile& f) { return f.name == file; });
        if (it == existing.end() || it->text != text) {
            plan.files[file] = text;
            plan.summary.push_back((base_prof.isObject() ? "changed profile " : "new profile ") + name);
        }
    }

    // Settings: only what differs from the base.
    std::ostringstream s;
    std::vector<std::string> removed_profiles, removed_zones, removed_maps, removed_sets;
    for (const auto& [name, _] : base["profiles"].object()) {
        if (!draft["profiles"].has(name)) {
            removed_profiles.push_back(name);
            plan.summary.push_back("removed profile " + name);
        }
    }

    std::ostringstream apps;
    if (draft["default_profile"] != base["default_profile"]) {
        apps << "  default_profile = " << tomlString(draft["default_profile"].str()) << '\n';
        plan.summary.push_back("default profile " + draft["default_profile"].str());
    }
    if (draft["default_shortcut"] != base["default_shortcut"]) {
        apps << "  default_shortcut = " << tomlString(draft["default_shortcut"].str()) << '\n';
    }
    const bool rules_changed = draft["title_rules"] != base["title_rules"];
    if (rules_changed && draft["title_rules"].array().empty()) {
        apps << "  title_rules = []\n";
    }
    std::ostringstream maps;
    for (const auto& [cls, m] : draft["mappings"].object()) {
        if (base["mappings"][cls] == m) continue;
        Value clean;
        if (!m["profile"].str().empty()) clean["profile"] = m["profile"];
        if (!m["shortcut"].str().empty()) clean["shortcut"] = m["shortcut"];
        if (!clean.isObject()) {
            if (base["mappings"].has(cls)) removed_maps.push_back(cls);
            continue;
        }
        maps << "  " << tomlKey(cls) << " = " << tomlValue(clean) << '\n';
        plan.summary.push_back("mapping " + cls);
    }
    for (const auto& [cls, _] : base["mappings"].object()) {
        if (!draft["mappings"].has(cls)) removed_maps.push_back(cls);
    }
    std::ostringstream device;
    for (const auto& [key, _] : kDeviceTiming) {
        const Value& now = draft["device"][key];
        if (now.isNumber() && now != base["device"][key]) {
            device << "  " << key << " = " << formatNumber(now.asNumber(), true) << '\n';
            plan.summary.push_back(std::string(key));
        }
    }
    if (!device.str().empty()) s << "[device]\n" << device.str() << '\n';
    if (!apps.str().empty()) s << "[apps]\n" << apps.str() << '\n';
    if (!maps.str().empty()) s << "[apps.mappings]\n" << maps.str() << '\n';
    if (rules_changed && !draft["title_rules"].array().empty()) {
        for (const auto& r : draft["title_rules"].array()) {
            s << "[[apps.title_rules]]\n  contains = " << tomlString(r["contains"].str()) << '\n';
            if (!r["class"].str().empty()) s << "  class = " << tomlString(r["class"].str()) << '\n';
            if (!r["profile"].str().empty()) s << "  profile = " << tomlString(r["profile"].str()) << '\n';
            if (!r["shortcut"].str().empty()) s << "  shortcut = " << tomlString(r["shortcut"].str()) << '\n';
            s << '\n';
        }
        plan.summary.push_back("title rules");
    }

    std::ostringstream zones;
    for (const auto& [z, keys] : draft["zones"].object()) {
        if (base["zones"][z] == keys) continue;
        zones << "  " << tomlKey(z) << " = " << tomlValue(keys) << '\n';
        plan.summary.push_back("zone " + z);
    }
    for (const auto& [z, _] : base["zones"].object()) {
        if (!draft["zones"].has(z)) removed_zones.push_back(z);
    }
    if (!zones.str().empty()) s << "[zones]\n" << zones.str() << '\n';

    for (const auto& [set, sc] : draft["shortcuts"].object()) {
        if (base["shortcuts"][set] == sc) continue;
        s << "[shortcuts." << tomlKey(set) << "]\n";
        if (!sc["color"].str().empty()) s << "  color = " << tomlString(sc["color"].str()) << '\n';
        for (const auto& [mods, keys] : sc["combos"].object()) {
            s << "  " << tomlKey(mods) << " = " << tomlValue(keys) << '\n';
        }
        s << '\n';
        plan.summary.push_back("shortcut set " + set);
    }
    for (const auto& [set, _] : base["shortcuts"].object()) {
        if (!draft["shortcuts"].has(set)) removed_sets.push_back(set);
    }

    auto list = [](const std::vector<std::string>& v) {
        Value arr{json::Array{}};
        for (const auto& e : v) arr.push(Value(e));
        return tomlValue(arr);
    };
    if (!removed_profiles.empty() || !removed_zones.empty() || !removed_maps.empty() || !removed_sets.empty()) {
        s << "# Entries of config.toml deleted in the configurator.\n[remove]\n";
        if (!removed_profiles.empty()) s << "  profiles = " << list(removed_profiles) << '\n';
        if (!removed_zones.empty()) s << "  zones = " << list(removed_zones) << '\n';
        if (!removed_maps.empty()) s << "  mappings = " << list(removed_maps) << '\n';
        if (!removed_sets.empty()) s << "  shortcuts = " << list(removed_sets) << '\n';
    }

    const std::string settings = s.str();
    const bool had_settings = managed_on_disk.count(kSettingsFile) > 0;
    if (!settings.empty()) {
        const std::string text = std::string(kManagedMarker) +
                                 ".\n# App mappings, title rules, zones and shortcut sets changed in "
                                 "`sinoctl ui`.\n# These override config.toml entry by entry.\n\n" +
                                 settings;
        auto existing = profileFiles(config_path);
        const auto it = std::find_if(existing.begin(), existing.end(), [](const SourceFile& f) { return f.name == kSettingsFile; });
        if (it == existing.end() || it->text != text) plan.files[kSettingsFile] = text;
    } else if (had_settings) {
        plan.files[kSettingsFile] = std::nullopt;
    }

    // Managed profile files no longer needed.
    for (const auto& file : managed_on_disk) {
        if (file == kSettingsFile || keep.count(file)) continue;
        plan.files[file] = std::nullopt;
        const std::string name = file.substr(0, file.size() - 5);
        if (draft["profiles"].has(name)) plan.summary.push_back("profile " + name + " back to config.toml");
    }
    return plan;
}

std::string applyPlan(const SavePlan& plan, const std::string& config_path) {
    const fs::path dir = profilesDir(config_path);
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec) return "cannot create " + dir.string() + ": " + ec.message();
    std::string error;
    for (const auto& [name, content] : plan.files) {
        if (content && !writeAtomically(dir / name, *content, error)) return error;
    }
    for (const auto& [name, content] : plan.files) {
        if (!content) {
            // Only ever delete files the configurator manages.
            const std::string text = readFile(dir / name);
            if (isManaged(text)) fs::remove(dir / name, ec);
        }
    }
    return {};
}

std::string paramToString(const Value& value) {
    switch (value.type()) {
        case Value::Type::String: return value.asString();
        case Value::Type::Bool: return value.asBool() ? "true" : "false";
        case Value::Type::Number: {
            const double n = value.asNumber();
            if (std::floor(n) == n && std::fabs(n) < 9e15) return std::to_string(static_cast<long long>(n));
            char buf[40];
            std::snprintf(buf, sizeof(buf), "%.10g", n);
            return buf;
        }
        case Value::Type::Array: {
            std::string out;
            for (const auto& e : value.array()) {
                if (!out.empty()) out += ',';
                out += paramToString(e);
            }
            return out;
        }
        default: return {};
    }
}

ParameterMap paramsToMap(const Value& params) {
    ParameterMap out;
    for (const auto& [k, v] : params.object()) {
        if (!v.isNull()) out[k] = paramToString(v);
    }
    return out;
}

std::vector<Issue> checkModel(const Value& model, const SchemaLookup& schemas, const KeyboardModel& keyboard) {
    std::vector<Issue> issues;
    auto add = [&](std::string path, std::string message, bool warning = false) {
        issues.push_back({std::move(path), std::move(message), warning, 0});
    };
    auto isKey = [&](const std::string& label) { return keyboard.indexForKey(label).has_value(); };
    static const std::regex name_re("^[A-Za-z0-9_-]+$");
    const Value& zones = model["zones"];

    for (const auto& [name, prof] : model["profiles"].object()) {
        const std::string ppath = "profiles." + name;
        if (!std::regex_match(name, name_re)) add(ppath, "Profile names may only use letters, digits, _ and -.");
        const auto& layers = prof["layers"].array();
        if (layers.empty()) add(ppath, "This profile has no layers, so the keyboard would go dark.", true);
        for (std::size_t i = 0; i < layers.size(); ++i) {
            const Value& l = layers[i];
            const std::string lpath = ppath + ".layers." + std::to_string(i);
            const std::string type = l["type"].str();
            const EffectSchema* schema = schemas ? schemas(type) : nullptr;
            if (schema == nullptr) {
                add(lpath + ".type", "Unknown effect \"" + type + "\".");
                continue;
            }
            for (const auto& z : l["zones"].array()) {
                if (!zones.has(z.str())) add(lpath + ".zones", "Zone \"" + z.str() + "\" does not exist.");
            }
            for (const auto& k : l["keys"].array()) {
                if (!isKey(k.str())) add(lpath + ".keys", "\"" + k.str() + "\" is not a key on this board.");
            }
            const std::string blend = l["blend"].str("normal");
            if (blend != "normal" && blend != "add" && blend != "multiply" && blend != "screen") {
                add(lpath + ".blend", "Blend must be normal, add, multiply or screen.");
            }
            const double op = l["opacity"].asNumber(1.0);
            if (!(op >= 0.0 && op <= 1.0)) add(lpath + ".opacity", "Opacity must be between 0 and 1.");
            for (const auto& [key, v] : l["params"].object()) {
                const std::string at = lpath + ".params." + key;
                if (key == "theme") {
                    // Layer-level: true / false / "primary" / "tertiary".
                    const std::string mode = paramToString(v);
                    if (!v.isBool() && mode != "primary" && mode != "tertiary" && mode != "true" && mode != "false") {
                        add(at, "theme must be true, false, \"primary\" or \"tertiary\".");
                    }
                    continue;
                }
                const ParamSpec* p = findSpec(schema, key);
                if (p == nullptr) {
                    add(at, "\"" + key + "\" is not a setting of " + schema->name + "; it will be ignored.", true);
                    continue;
                }
                using T = ParamSpec::Type;
                auto range = [&](double n) {
                    char buf[160];
                    if (n < p->min) {
                        std::snprintf(buf, sizeof(buf), "%g is below the minimum %g.", n, p->min);
                        add(at, buf);
                    } else if (n > p->max) {
                        std::snprintf(buf, sizeof(buf), "%g is above the maximum %g.", n, p->max);
                        add(at, buf);
                    }
                };
                switch (p->type) {
                    case T::Float:
                        if (!v.isNumber()) add(at, "\"" + paramToString(v) + "\" is not a number.");
                        else range(v.asNumber());
                        break;
                    case T::Int:
                        if (!v.isNumber() || std::floor(v.asNumber()) != v.asNumber()) add(at, "\"" + paramToString(v) + "\" is not a whole number.");
                        else range(v.asNumber());
                        break;
                    case T::Bool:
                        if (!v.isBool()) add(at, "Must be true or false.");
                        break;
                    case T::Color:
                        if (!v.isString() || !std::regex_match(v.asString(), hexColor())) {
                            add(at, "\"" + paramToString(v) + "\" is not a colour like #FF8800 or @accent.");
                        }
                        break;
                    case T::ColorList: {
                        const auto list = listOf(v);
                        if (list.empty()) add(at, "Needs at least one colour.");
                        for (std::size_t c = 0; c < list.size(); ++c) {
                            if (!std::regex_match(list[c], hexColor())) {
                                add(at, "Colour " + std::to_string(c + 1) + " (\"" + list[c] + "\") is not like #FF8800.");
                            }
                        }
                        break;
                    }
                    case T::Enum:
                        if (!p->open && std::find(p->options.begin(), p->options.end(), v.str()) == p->options.end()) {
                            std::string opts;
                            for (const auto& o : p->options) opts += (opts.empty() ? "" : ", ") + o;
                            add(at, "\"" + paramToString(v) + "\" is not one of " + opts + ".");
                        }
                        break;
                    case T::KeyList:
                        for (const auto& k : listOf(v)) {
                            if (!isKey(k)) add(at, "\"" + k + "\" is not a key on this board.");
                        }
                        break;
                    case T::String: break;
                }
            }
        }
    }
    for (const auto& [z, keys] : zones.object()) {
        if (!std::regex_match(z, name_re)) add("zones." + z, "Zone names may only use letters, digits, _ and -.");
        std::string missing;
        for (const auto& k : keys.array()) {
            if (!isKey(k.str())) missing += (missing.empty() ? "" : ", ") + k.str();
        }
        if (!missing.empty()) add("zones." + z, missing + " not on this board; skipped.", true);
    }
    for (const auto& [cls, m] : model["mappings"].object()) {
        if (!m["profile"].str().empty() && !model["profiles"].has(m["profile"].str())) {
            add("mappings." + cls, "Profile \"" + m["profile"].str() + "\" does not exist.");
        }
        if (!m["shortcut"].str().empty() && !model["shortcuts"].has(m["shortcut"].str())) {
            add("mappings." + cls, "Shortcut set \"" + m["shortcut"].str() + "\" does not exist.");
        }
    }
    const auto& rules = model["title_rules"].array();
    for (std::size_t i = 0; i < rules.size(); ++i) {
        const std::string at = "title_rules." + std::to_string(i);
        if (rules[i]["contains"].str().empty()) add(at + ".contains", "A rule needs some title text to match.");
        if (rules[i]["profile"].str().empty() && rules[i]["shortcut"].str().empty()) {
            add(at + ".profile", "A rule needs a profile or a shortcut set.");
        }
        if (!rules[i]["profile"].str().empty() && !model["profiles"].has(rules[i]["profile"].str())) {
            add(at + ".profile", "Profile \"" + rules[i]["profile"].str() + "\" does not exist.");
        }
    }
    struct Range { const char* key; int min; int max; };
    static const Range kRanges[] = {{"frame_interval_ms", 1, 1000}, {"reactive_frame_interval_ms", 0, 1000},
                                    {"min_send_interval_ms", 0, 1000}, {"transition_ms", 0, 5000},
                                    {"brightness", 0, 100}};
    for (const auto& r : kRanges) {
        const Value& v = model["device"][r.key];
        if (v.isNull()) continue;
        if (!v.isNumber() || std::floor(v.asNumber()) != v.asNumber() || v.asNumber() < r.min || v.asNumber() > r.max) {
            add(std::string("device.") + r.key,
                "Must be a whole number from " + std::to_string(r.min) + " to " + std::to_string(r.max) + ".");
        }
    }

    const std::string def = model["default_profile"].str();
    if (!def.empty() && !model["profiles"].has(def)) {
        add("default_profile", "Default profile \"" + def + "\" does not exist.");
    }
    return issues;
}

Value issuesToJson(const std::vector<Issue>& issues) {
    json::Array out;
    for (const auto& i : issues) {
        Value v;
        v["path"] = Value(i.path);
        v["message"] = Value(i.message);
        if (i.warning) v["level"] = Value("warn");
        if (i.line > 0) v["line"] = Value(i.line);
        out.push_back(v);
    }
    return Value(std::move(out));
}

std::vector<bool> layerMask(const Value& layer, const Value& zones, const KeyboardModel& keyboard) {
    const auto& z = layer["zones"].array();
    const auto& k = layer["keys"].array();
    std::vector<bool> mask(keyboard.keyCount(), z.empty() && k.empty());
    for (const auto& zone : z) {
        for (const auto& label : zones[zone.str()].array()) {
            if (auto idx = keyboard.indexForKey(label.str())) mask[*idx] = true;
        }
    }
    for (const auto& label : k) {
        if (auto idx = keyboard.indexForKey(label.str())) mask[*idx] = true;
    }
    return mask;
}

void applyTheme(const std::string& type, ParameterMap& params, const Theme& theme,
                std::vector<std::string>* unknown) {
    if (auto it = params.find("theme"); it != params.end()) {
        std::string mode = it->second;
        std::transform(mode.begin(), mode.end(), mode.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        params.erase(it);
        if (mode != "false" && mode != "0" && mode != "off" && mode != "none") {
            for (const auto& [key, value] : Theme::recipe(type, mode)) params.emplace(key, value);
        }
    }
    for (auto& [key, value] : params) {
        if (Theme::hasToken(value)) value = theme.resolve(value, unknown);
    }
}

LayerStack buildStack(const Value& layers, const Value& zones, const KeyboardModel& keyboard,
                      const PresetRegistry& registry, const Theme* theme) {
    LayerStack stack;
    const auto& list = layers.array();
    for (std::size_t i = 0; i < list.size(); ++i) {
        const Value& l = list[i];
        const std::string type = l["type"].str("static_color");
        std::unique_ptr<LightingPreset> preset;
        try {
            preset = registry.create(type);
        } catch (const std::exception&) {
            throw std::runtime_error("layer " + std::to_string(i + 1) + ": unknown effect \"" + type + "\"");
        }
        ParameterMap params = paramsToMap(l["params"]);
        if (theme != nullptr) applyTheme(type, params, *theme);
        try {
            preset->configure(params);
        } catch (const std::exception& ex) {
            throw std::runtime_error("layer " + std::to_string(i + 1) + " (" + type + "): " + ex.what());
        }
        LayerStyle style;
        style.opacity = std::clamp(l["opacity"].asNumber(1.0), 0.0, 1.0);
        style.blend = parseBlendMode(l["blend"].str("normal"));
        stack.presets.push_back(std::move(preset));
        stack.masks.push_back(layerMask(l, zones, keyboard));
        stack.styles.push_back(style);
        stack.params.push_back(std::move(params));
        if (l["enabled"].asBool(true)) stack.draw_list.push_back(i);
    }
    return stack;
}

}  // namespace kb::cfg::configmodel
