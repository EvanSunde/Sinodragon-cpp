#pragma once

#include <string>
#include <utility>
#include <vector>

namespace kb::cfg {

// What an effect is and which settings it takes, so the configurator UI can
// draw a control for every setting and explain it. Each preset fills this in
// from describe(); the ranges and defaults must match what its configure()
// actually does with the value.
struct ParamSpec {
    enum class Type {
        Float,
        Int,
        Bool,
        Color,      // "#RRGGBB"
        ColorList,  // list of "#RRGGBB" (a TOML array or a comma-separated string)
        Enum,       // one of `options`
        KeyList,    // list of key labels from the layout
        String,     // free text (a signal or metric name, say)
    };

    std::string key;
    Type type{Type::Float};
    // Numbers: the range the UI offers and the slider step. A value outside it
    // is reported by the live check.
    double min{0.0};
    double max{1.0};
    double step{0.01};
    // In config syntax: "0.5", "true", "#FF0000", "#000000,#FF4500" for
    // colour lists, "A,S,D,F" for key lists. Empty for a list means empty.
    std::string default_value;
    std::vector<std::string> options;  // Enum only
    // What the setting does visually, in plain language: "Higher = faster
    // ripples that fade sooner", not "the ripple speed".
    std::string help;
    // Section in the UI. Empty is the main section; others are "Reactive",
    // "Colours", "Controls" or "Advanced" (Advanced starts collapsed).
    std::string group;
    // Leaving it unset switches a feature off (e.g. rainbow_wave's tint), so
    // the UI does not write the default when a layer is created.
    bool optional{false};
    // Enum only: values outside `options` are accepted too (a metric name).
    bool open{false};

    ParamSpec& in(std::string group_name) {
        group = std::move(group_name);
        return *this;
    }
    ParamSpec& opt() {
        optional = true;
        return *this;
    }
    ParamSpec& openEnum() {
        open = true;
        return *this;
    }
};

struct EffectSchema {
    std::string name;         // "Liquid plasma"
    std::string category;     // ambient | reactive | game | status | utility
    std::string description;  // one sentence
    std::vector<ParamSpec> params;
};

[[nodiscard]] const char* paramTypeName(ParamSpec::Type type);

// Terse builders so each preset's describe() reads like a table.
namespace schema {

ParamSpec real(std::string key, double min, double max, double step, double def, std::string help);
ParamSpec integer(std::string key, int min, int max, int def, std::string help);
ParamSpec flag(std::string key, bool def, std::string help);
ParamSpec color(std::string key, std::string def, std::string help);
ParamSpec colors(std::string key, std::string def, std::string help);
ParamSpec choice(std::string key, std::vector<std::string> options, std::string def, std::string help);
ParamSpec keys(std::string key, std::string def, std::string help);
ParamSpec text(std::string key, std::string def, std::string help);

}  // namespace schema

}  // namespace kb::cfg
