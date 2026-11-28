#include "keyboard_configurator/effect_schema.hpp"

#include <iomanip>
#include <sstream>

namespace kb::cfg {

const char* paramTypeName(ParamSpec::Type type) {
    switch (type) {
        case ParamSpec::Type::Float: return "float";
        case ParamSpec::Type::Int: return "int";
        case ParamSpec::Type::Bool: return "bool";
        case ParamSpec::Type::Color: return "color";
        case ParamSpec::Type::ColorList: return "colors";
        case ParamSpec::Type::Enum: return "enum";
        case ParamSpec::Type::KeyList: return "keys";
        case ParamSpec::Type::String: return "string";
    }
    return "string";
}

namespace schema {

namespace {

std::string number(double value) {
    std::ostringstream out;
    out << std::setprecision(10) << value;
    return out.str();
}

ParamSpec base(std::string key, ParamSpec::Type type, std::string def, std::string help) {
    ParamSpec spec;
    spec.key = std::move(key);
    spec.type = type;
    spec.default_value = std::move(def);
    spec.help = std::move(help);
    return spec;
}

}  // namespace

ParamSpec real(std::string key, double min, double max, double step, double def, std::string help) {
    ParamSpec spec = base(std::move(key), ParamSpec::Type::Float, number(def), std::move(help));
    spec.min = min;
    spec.max = max;
    spec.step = step;
    return spec;
}

ParamSpec integer(std::string key, int min, int max, int def, std::string help) {
    ParamSpec spec = base(std::move(key), ParamSpec::Type::Int, std::to_string(def), std::move(help));
    spec.min = min;
    spec.max = max;
    spec.step = 1;
    return spec;
}

ParamSpec flag(std::string key, bool def, std::string help) {
    return base(std::move(key), ParamSpec::Type::Bool, def ? "true" : "false", std::move(help));
}

ParamSpec color(std::string key, std::string def, std::string help) {
    return base(std::move(key), ParamSpec::Type::Color, std::move(def), std::move(help));
}

ParamSpec colors(std::string key, std::string def, std::string help) {
    return base(std::move(key), ParamSpec::Type::ColorList, std::move(def), std::move(help));
}

ParamSpec choice(std::string key, std::vector<std::string> options, std::string def, std::string help) {
    ParamSpec spec = base(std::move(key), ParamSpec::Type::Enum, std::move(def), std::move(help));
    spec.options = std::move(options);
    return spec;
}

ParamSpec keys(std::string key, std::string def, std::string help) {
    return base(std::move(key), ParamSpec::Type::KeyList, std::move(def), std::move(help));
}

ParamSpec text(std::string key, std::string def, std::string help) {
    return base(std::move(key), ParamSpec::Type::String, std::move(def), std::move(help));
}

}  // namespace schema

}  // namespace kb::cfg
