#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

// A small JSON value with a parser and a writer, for the configurator's HTTP
// API. json_lite.hpp stays for the compositor IPC, where a streaming scan of
// huge event objects is what is wanted; this is for request and reply bodies,
// which are small and need building as much as reading.
namespace kb::cfg::json {

class Value;
using Array = std::vector<Value>;
// Ordered by key, so replies are stable and diffable.
using Object = std::map<std::string, Value>;

class Value {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    Value() = default;
    Value(std::nullptr_t) {}
    Value(bool b) : type_(Type::Bool), bool_(b) {}
    Value(int n) : type_(Type::Number), number_(n) {}
    Value(long n) : type_(Type::Number), number_(static_cast<double>(n)) {}
    Value(long long n) : type_(Type::Number), number_(static_cast<double>(n)) {}
    Value(unsigned n) : type_(Type::Number), number_(n) {}
    Value(unsigned long n) : type_(Type::Number), number_(static_cast<double>(n)) {}
    Value(unsigned long long n) : type_(Type::Number), number_(static_cast<double>(n)) {}
    Value(double n) : type_(Type::Number), number_(n) {}
    Value(const char* s) : type_(Type::String), string_(s) {}
    Value(std::string s) : type_(Type::String), string_(std::move(s)) {}
    Value(Array a) : type_(Type::Array), array_(std::make_shared<Array>(std::move(a))) {}
    Value(Object o) : type_(Type::Object), object_(std::make_shared<Object>(std::move(o))) {}

    [[nodiscard]] Type type() const noexcept { return type_; }
    [[nodiscard]] bool isNull() const noexcept { return type_ == Type::Null; }
    [[nodiscard]] bool isBool() const noexcept { return type_ == Type::Bool; }
    [[nodiscard]] bool isNumber() const noexcept { return type_ == Type::Number; }
    [[nodiscard]] bool isString() const noexcept { return type_ == Type::String; }
    [[nodiscard]] bool isArray() const noexcept { return type_ == Type::Array; }
    [[nodiscard]] bool isObject() const noexcept { return type_ == Type::Object; }

    [[nodiscard]] bool asBool(bool fallback = false) const { return isBool() ? bool_ : fallback; }
    [[nodiscard]] double asNumber(double fallback = 0.0) const { return isNumber() ? number_ : fallback; }
    [[nodiscard]] const std::string& asString() const;
    [[nodiscard]] std::string str(const std::string& fallback = {}) const {
        return isString() ? string_ : fallback;
    }

    // Copy-on-write containers: copying a Value is cheap, mutating detaches.
    [[nodiscard]] const Array& array() const;
    [[nodiscard]] const Object& object() const;
    Array& array();
    Object& object();

    // Object access. The const form returns null for a missing key.
    [[nodiscard]] const Value& operator[](const std::string& key) const;
    Value& operator[](const std::string& key);  // makes this an object if null
    [[nodiscard]] bool has(const std::string& key) const;

    void push(Value v);  // makes this an array if null

    [[nodiscard]] std::string dump() const;

    friend bool operator==(const Value& a, const Value& b);
    friend bool operator!=(const Value& a, const Value& b) { return !(a == b); }

private:
    Type type_{Type::Null};
    bool bool_{false};
    double number_{0.0};
    std::string string_;
    std::shared_ptr<Array> array_;
    std::shared_ptr<Object> object_;
};

struct ParseError : std::runtime_error {
    explicit ParseError(const std::string& what) : std::runtime_error(what) {}
};

// Throws ParseError with the byte offset of the problem.
[[nodiscard]] Value parse(const std::string& text);

// A JSON string literal, quotes included.
[[nodiscard]] std::string quote(const std::string& text);

}  // namespace kb::cfg::json
