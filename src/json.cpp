#include "keyboard_configurator/json.hpp"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace kb::cfg::json {

namespace {

const Value kNull;
const std::string kEmpty;
const Array kEmptyArray;
const Object kEmptyObject;

void appendUtf8(std::string& out, std::uint32_t cp) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

class Parser {
public:
    explicit Parser(const std::string& text) : s_(text) {}

    Value document() {
        Value v = value(0);
        ws();
        if (i_ != s_.size()) {
            fail("unexpected trailing characters");
        }
        return v;
    }

private:
    [[noreturn]] void fail(const std::string& what) const {
        throw ParseError("JSON " + what + " at offset " + std::to_string(i_));
    }
    void ws() {
        while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\t' || s_[i_] == '\n' || s_[i_] == '\r')) {
            ++i_;
        }
    }
    bool take(char c) {
        ws();
        if (i_ < s_.size() && s_[i_] == c) {
            ++i_;
            return true;
        }
        return false;
    }
    void expect(char c) {
        if (!take(c)) {
            fail(std::string("expected '") + c + "'");
        }
    }
    bool literal(const char* word) {
        std::size_t n = 0;
        while (word[n] != '\0') ++n;
        if (s_.compare(i_, n, word) == 0) {
            i_ += n;
            return true;
        }
        return false;
    }

    Value value(int depth) {
        if (depth > 64) {
            fail("nesting too deep");
        }
        ws();
        if (i_ >= s_.size()) {
            fail("unexpected end");
        }
        const char c = s_[i_];
        if (c == '{') {
            ++i_;
            Object obj;
            if (take('}')) return Value(std::move(obj));
            do {
                ws();
                if (i_ >= s_.size() || s_[i_] != '"') fail("expected a key");
                std::string key = string();
                expect(':');
                obj[std::move(key)] = value(depth + 1);
            } while (take(','));
            expect('}');
            return Value(std::move(obj));
        }
        if (c == '[') {
            ++i_;
            Array arr;
            if (take(']')) return Value(std::move(arr));
            do {
                arr.push_back(value(depth + 1));
            } while (take(','));
            expect(']');
            return Value(std::move(arr));
        }
        if (c == '"') return Value(string());
        if (literal("true")) return Value(true);
        if (literal("false")) return Value(false);
        if (literal("null")) return Value();
        return number();
    }

    Value number() {
        const std::size_t start = i_;
        if (i_ < s_.size() && (s_[i_] == '-' || s_[i_] == '+')) ++i_;
        while (i_ < s_.size() && (std::isdigit(static_cast<unsigned char>(s_[i_])) || s_[i_] == '.' ||
                                  s_[i_] == 'e' || s_[i_] == 'E' || s_[i_] == '-' || s_[i_] == '+')) {
            ++i_;
        }
        if (start == i_) fail("unexpected character");
        const std::string token = s_.substr(start, i_ - start);
        char* end = nullptr;
        const double v = std::strtod(token.c_str(), &end);
        if (end == nullptr || *end != '\0' || !std::isfinite(v)) {
            i_ = start;
            fail("bad number");
        }
        return Value(v);
    }

    std::uint32_t hex4() {
        if (i_ + 4 > s_.size()) fail("bad \\u escape");
        std::uint32_t v = 0;
        for (int k = 0; k < 4; ++k) {
            const char c = s_[i_++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<std::uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<std::uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= static_cast<std::uint32_t>(c - 'A' + 10);
            else fail("bad \\u escape");
        }
        return v;
    }

    std::string string() {
        ++i_;  // opening quote
        std::string out;
        while (true) {
            if (i_ >= s_.size()) fail("unterminated string");
            const char c = s_[i_++];
            if (c == '"') break;
            if (static_cast<unsigned char>(c) < 0x20) fail("control character in string");
            if (c != '\\') {
                out.push_back(c);
                continue;
            }
            if (i_ >= s_.size()) fail("unterminated escape");
            const char e = s_[i_++];
            switch (e) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    std::uint32_t cp = hex4();
                    if (cp >= 0xD800 && cp < 0xDC00 && i_ + 1 < s_.size() && s_[i_] == '\\' && s_[i_ + 1] == 'u') {
                        i_ += 2;
                        const std::uint32_t lo = hex4();
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    }
                    appendUtf8(out, cp);
                    break;
                }
                default: fail("bad escape");
            }
        }
        return out;
    }

    const std::string& s_;
    std::size_t i_{0};
};

void write(const Value& v, std::string& out) {
    switch (v.type()) {
        case Value::Type::Null: out += "null"; break;
        case Value::Type::Bool: out += v.asBool() ? "true" : "false"; break;
        case Value::Type::Number: {
            const double n = v.asNumber();
            if (!std::isfinite(n)) {
                out += "null";
            } else if (std::floor(n) == n && std::fabs(n) < 1e15) {
                out += std::to_string(static_cast<long long>(n));
            } else {
                char buf[32];
                std::snprintf(buf, sizeof(buf), "%.10g", n);
                out += buf;
            }
            break;
        }
        case Value::Type::String: out += quote(v.asString()); break;
        case Value::Type::Array: {
            out.push_back('[');
            bool first = true;
            for (const auto& e : v.array()) {
                if (!first) out.push_back(',');
                first = false;
                write(e, out);
            }
            out.push_back(']');
            break;
        }
        case Value::Type::Object: {
            out.push_back('{');
            bool first = true;
            for (const auto& [k, e] : v.object()) {
                if (!first) out.push_back(',');
                first = false;
                out += quote(k);
                out.push_back(':');
                write(e, out);
            }
            out.push_back('}');
            break;
        }
    }
}

}  // namespace

const std::string& Value::asString() const {
    return isString() ? string_ : kEmpty;
}

const Array& Value::array() const {
    return isArray() ? *array_ : kEmptyArray;
}
const Object& Value::object() const {
    return isObject() ? *object_ : kEmptyObject;
}
Array& Value::array() {
    if (!isArray()) {
        *this = Value(Array{});
    } else if (array_.use_count() > 1) {
        array_ = std::make_shared<Array>(*array_);
    }
    return *array_;
}
Object& Value::object() {
    if (!isObject()) {
        *this = Value(Object{});
    } else if (object_.use_count() > 1) {
        object_ = std::make_shared<Object>(*object_);
    }
    return *object_;
}

const Value& Value::operator[](const std::string& key) const {
    if (!isObject()) return kNull;
    auto it = object_->find(key);
    return it == object_->end() ? kNull : it->second;
}
Value& Value::operator[](const std::string& key) {
    return object()[key];
}
bool Value::has(const std::string& key) const {
    return isObject() && object_->count(key) > 0;
}
void Value::push(Value v) {
    array().push_back(std::move(v));
}

std::string Value::dump() const {
    std::string out;
    write(*this, out);
    return out;
}

bool operator==(const Value& a, const Value& b) {
    if (a.type_ != b.type_) return false;
    switch (a.type_) {
        case Value::Type::Null: return true;
        case Value::Type::Bool: return a.bool_ == b.bool_;
        case Value::Type::Number: return a.number_ == b.number_;
        case Value::Type::String: return a.string_ == b.string_;
        case Value::Type::Array: return a.array() == b.array();
        case Value::Type::Object: return a.object() == b.object();
    }
    return false;
}

Value parse(const std::string& text) {
    return Parser(text).document();
}

std::string quote(const std::string& text) {
    std::string out;
    out.reserve(text.size() + 2);
    out.push_back('"');
    for (unsigned char c : text) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    out.push_back('"');
    return out;
}

}  // namespace kb::cfg::json
