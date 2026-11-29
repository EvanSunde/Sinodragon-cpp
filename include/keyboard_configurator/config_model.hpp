#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "keyboard_configurator/effect_schema.hpp"
#include "keyboard_configurator/json.hpp"
#include "keyboard_configurator/keyboard_model.hpp"
#include "keyboard_configurator/preset_registry.hpp"
#include "keyboard_configurator/types.hpp"

namespace kb::cfg {
class Theme;
}

namespace toml {
inline namespace v3 {
class table;
}
}  // namespace toml

// The configurator's view of the config, and how it is stored.
//
// config.toml is hand-written and commented, so the UI never rewrites it.
// Instead the loader reads every *.toml in profiles.d/ next to it and merges
// them over config.toml, in two passes: hand-written files first, then the
// files the UI manages (those starting with kManagedMarker), each pass in
// alphabetical order. The UI writes:
//
//   profiles.d/<profile>.toml   one profile it created or changed
//   profiles.d/ui.settings.toml app mappings, title rules, zones and shortcut
//                               sets it changed, plus a [remove] table naming
//                               entries of config.toml it deleted
//
// Merging is by key: a profile, zone, mapping or shortcut set in a later file
// replaces the whole entry of the same name; other tables merge member by
// member; arrays (title rules among them) replace.
namespace kb::cfg::configmodel {

constexpr const char* kManagedMarker = "# Managed by the Sinodragon configurator";
constexpr const char* kSettingsFile = "ui.settings.toml";

// Stand-ins for files in profiles.d, by file name: content to use instead of
// what is on disk, or nullopt for "this file does not exist". Used to check a
// save with the real loader before anything is written.
using FileOverrides = std::map<std::string, std::optional<std::string>>;

[[nodiscard]] std::filesystem::path profilesDir(const std::string& config_path);

struct SourceFile {
    std::string name;  // file name within profiles.d
    std::string text;
    bool managed{false};
};

// profiles.d as the loader will read it, overrides applied, in merge order.
[[nodiscard]] std::vector<SourceFile> profileFiles(const std::string& config_path,
                                                   const FileOverrides& overrides = {});

struct Merged;
// config.toml merged with profiles.d. Without managed files it is the
// hand-written base the UI diffs against. Throws std::runtime_error naming
// the file, line and column of a syntax error.
struct LoadOptions {
    bool include_managed{true};
    // Filled with the names of profiles that come from a managed file.
    std::set<std::string>* managed_profiles{nullptr};
};
[[nodiscard]] std::shared_ptr<toml::table> loadMerged(const std::string& config_path,
                                                      const FileOverrides& overrides = {},
                                                      LoadOptions options = {});

// --- The JSON model the UI edits ----------------------------------------
//
// {
//   "profiles": { "<name>": { "layers": [ { "type", "params": {..}, "zones": [..],
//                 "keys": [..], "blend", "opacity", "enabled", "name"? } ], "source": "config"|"ui" } },
//   "zones": { "<name>": ["Label", ..] },
//   "mappings": { "<class>": { "profile"?, "shortcut"? } },
//   "title_rules": [ { "contains", "class", "profile", "shortcut" } ],
//   "shortcuts": { "<set>": { "color", "combos": { "ctrl_shift": ["Label", ..] } } },
//   "default_profile", "default_shortcut"
// }
[[nodiscard]] json::Value toModel(const toml::table& merged,
                                  const std::set<std::string>& managed_profiles = {},
                                  std::map<std::string, int>* lines = nullptr);

// Fills defaults (blend normal, opacity 1, enabled true, empty lists) and drops
// UI-only fields, so two profiles compare equal exactly when they load the same.
[[nodiscard]] json::Value normalizeProfile(const json::Value& profile);

using SchemaLookup = std::function<const EffectSchema*(const std::string& type)>;

// A profile as TOML, as written to profiles.d (managed=true) or exported.
[[nodiscard]] std::string profileToToml(const std::string& name, const json::Value& profile,
                                        const SchemaLookup& schemas, bool managed);

struct SavePlan {
    FileOverrides files;               // what to write (content) or delete (nullopt)
    std::vector<std::string> summary;  // human-readable, one line per change
};
// The smallest set of profiles.d changes that makes the loaded config equal
// `draft`, given the hand-written `base` (toModel of loadMerged without
// managed files).
[[nodiscard]] SavePlan planSave(const json::Value& draft, const json::Value& base,
                                const std::string& config_path, const SchemaLookup& schemas);

// Writes a plan to disk: each file atomically (temp file + rename), deletions
// last. Returns an error message, or empty on success.
[[nodiscard]] std::string applyPlan(const SavePlan& plan, const std::string& config_path);

// --- Checks ---------------------------------------------------------------

struct Issue {
    std::string path;     // "profiles.storm.layers.1.params.speed"
    std::string message;  // plain language
    bool warning{false};  // the loader would accept it (and ignore the value)
    int line{0};          // in the TOML being checked, when known
};
[[nodiscard]] std::vector<Issue> checkModel(const json::Value& model, const SchemaLookup& schemas,
                                            const KeyboardModel& keyboard);
[[nodiscard]] json::Value issuesToJson(const std::vector<Issue>& issues);

// The daemon-wide settings the configurator edits ([device] LED correction
// and timing, [theme], [hypr], [chroma]): type, range, default, help, and
// whether a change applies live, on reload or on restart.
[[nodiscard]] json::Value settingsSchemaJson();

// A parameter value as configure() expects it: numbers, booleans and strings
// as text, arrays comma-joined. Matches what the TOML loader produces.
[[nodiscard]] std::string paramToString(const json::Value& value);
[[nodiscard]] ParameterMap paramsToMap(const json::Value& params);

// --- Off-screen and live rendering ----------------------------------------

// What an EffectEngine needs to draw one profile.
struct LayerStack {
    std::vector<std::unique_ptr<LightingPreset>> presets;
    std::vector<std::vector<bool>> masks;
    std::vector<LayerStyle> styles;
    std::vector<std::size_t> draw_list;  // enabled layers, bottom first
    std::vector<ParameterMap> params;
};
// Throws std::runtime_error for an unknown effect or a value configure()
// rejects, naming the layer.
// `theme` resolves `theme = true` and @tokens the way the loader does; without
// one they are passed through (and an effect may reject them).
[[nodiscard]] LayerStack buildStack(const json::Value& layers, const json::Value& zones,
                                    const KeyboardModel& keyboard, const PresetRegistry& registry,
                                    const Theme* theme = nullptr);

// The loader's theme step for one layer: `theme = true` (or "tertiary") fills
// in the effect's colour recipe where the layer sets nothing itself, then
// every @token becomes its colour. Removes the `theme` key.
void applyTheme(const std::string& type, ParameterMap& params, const Theme& theme,
                std::vector<std::string>* unknown = nullptr);
[[nodiscard]] std::vector<bool> layerMask(const json::Value& layer, const json::Value& zones,
                                          const KeyboardModel& keyboard);

}  // namespace kb::cfg::configmodel
