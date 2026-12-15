#include "mini_json.hpp"

#include <cerrno>
#include <climits>
#if !defined(__GNUC__) && !defined(__clang__)
#include <cmath>
#endif
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace mini_json {

class Parser {
public:
    Parser(const char* data, size_t len) : cur_(data), end_(data + len), start_(data) {}

    Value parse_root() {
        skip_ws();
        Value v = parse_value(0);
        skip_ws();
        if (cur_ != end_) {
            fail("unexpected trailing data");
        }
        return v;
    }

private:
    const char* cur_;
    const char* end_;
    const char* start_;

    static constexpr int kMaxDepth = 512;

    [[noreturn]] void fail(const char* msg) const {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%zu", static_cast<size_t>(cur_ - start_));
        throw std::runtime_error(std::string("JSON parse error at offset ") + buf + ": " + msg);
    }

    void skip_ws() {
        while (cur_ < end_) {
            char c = *cur_;
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
                ++cur_;
            } else {
                break;
            }
        }
    }

    char peek() const {
        if (cur_ >= end_) fail("unexpected end of input");
        return *cur_;
    }

    void expect(char ch) {
        if (peek() != ch) fail("unexpected character");
        ++cur_;
    }

    Value parse_value(int depth) {
        if (depth > kMaxDepth) fail("maximum nesting depth exceeded");
        skip_ws();
        char c = peek();
        switch (c) {
            case '{': return parse_object(depth + 1);
            case '[': return parse_array(depth + 1);
            case '"': return Value(parse_string());
            case 't': return parse_literal("true", Value(true));
            case 'f': return parse_literal("false", Value(false));
            case 'n': return parse_literal("null", Value(nullptr));
            default:
                if (c == '-' || (c >= '0' && c <= '9')) return parse_number();
                fail("invalid value");
        }
    }

    Value parse_literal(const char* lit, Value v) {
        size_t n = std::strlen(lit);
        if (static_cast<size_t>(end_ - cur_) < n || std::memcmp(cur_, lit, n) != 0) {
            fail("invalid literal");
        }
        cur_ += n;
        return v;
    }

    uint32_t parse_hex4() {
        if (end_ - cur_ < 4) fail("incomplete unicode escape");
        uint32_t code = 0;
        for (int i = 0; i < 4; ++i) {
            char c = *cur_++;
            code <<= 4;
            if (c >= '0' && c <= '9') code |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') code |= static_cast<uint32_t>(10 + c - 'a');
            else if (c >= 'A' && c <= 'F') code |= static_cast<uint32_t>(10 + c - 'A');
            else fail("invalid hex digit in \\u escape");
        }
        return code;
    }

    static void append_utf8(std::string& out, uint32_t cp) {
        if (cp <= 0x7F) {
            out.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7FF) {
            out.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp <= 0xFFFF) {
            out.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | ((cp >> 18) & 0x07)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }

    std::string parse_string() {
        expect('"');
        std::string out;
        while (cur_ < end_) {
            unsigned char uc = static_cast<unsigned char>(*cur_++);
            if (uc == '"') {
                return out;
            }
            if (uc < 0x20) {
                fail("unescaped control character in string");
            }
            if (uc != '\\') {
                out.push_back(static_cast<char>(uc));
                continue;
            }
            if (cur_ >= end_) fail("unterminated escape sequence");
            char esc = *cur_++;
            switch (esc) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    uint32_t cp = parse_hex4();
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        if (end_ - cur_ < 6 || cur_[0] != '\\' || cur_[1] != 'u') {
                            fail("missing low surrogate");
                        }
                        cur_ += 2;
                        uint32_t low = parse_hex4();
                        if (low < 0xDC00 || low > 0xDFFF) fail("invalid low surrogate");
                        cp = 0x10000 + (((cp - 0xD800) << 10) | (low - 0xDC00));
                    } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                        fail("unexpected low surrogate");
                    }
                    append_utf8(out, cp);
                    break;
                }
                default:
                    fail("invalid escape character");
            }
        }
        fail("unterminated string");
    }

    Value parse_number() {
        const char* num_start = cur_;
        if (*cur_ == '-') ++cur_;
        if (cur_ >= end_) fail("incomplete number");
        if (*cur_ == '0') {
            ++cur_;
            if (cur_ < end_ && *cur_ >= '0' && *cur_ <= '9') fail("leading zero in number");
        } else if (*cur_ >= '1' && *cur_ <= '9') {
            while (cur_ < end_ && *cur_ >= '0' && *cur_ <= '9') ++cur_;
        } else {
            fail("invalid number");
        }

        bool is_float = false;
        if (cur_ < end_ && *cur_ == '.') {
            is_float = true;
            ++cur_;
            if (cur_ >= end_ || *cur_ < '0' || *cur_ > '9') fail("invalid fraction in number");
            while (cur_ < end_ && *cur_ >= '0' && *cur_ <= '9') ++cur_;
        }
        if (cur_ < end_ && (*cur_ == 'e' || *cur_ == 'E')) {
            is_float = true;
            ++cur_;
            if (cur_ < end_ && (*cur_ == '+' || *cur_ == '-')) ++cur_;
            if (cur_ >= end_ || *cur_ < '0' || *cur_ > '9') fail("invalid exponent in number");
            while (cur_ < end_ && *cur_ >= '0' && *cur_ <= '9') ++cur_;
        }

        std::string token(num_start, static_cast<size_t>(cur_ - num_start));
        if (!is_float) {
            errno = 0;
            char* endptr = nullptr;
            long long iv = std::strtoll(token.c_str(), &endptr, 10);
            if (errno == 0 && endptr == token.c_str() + token.size()) {
                return Value(static_cast<int64_t>(iv));
            }
        }
        errno = 0;
        char* endptr = nullptr;
        double dv = std::strtod(token.c_str(), &endptr);
#if defined(__GNUC__) || defined(__clang__)
        if (errno == ERANGE || endptr != token.c_str() + token.size() || !__builtin_isfinite(dv)) {
#else
        if (errno == ERANGE || endptr != token.c_str() + token.size() || !std::isfinite(dv)) {
#endif
            fail("number out of range");
        }
        return Value(dv);
    }

    Value parse_array(int depth) {
        expect('[');
        Value arr = Value::array();
        skip_ws();
        if (peek() == ']') {
            ++cur_;
            return arr;
        }
        while (true) {
            arr.arr_val_->push_back(parse_value(depth));
            skip_ws();
            char c = peek();
            if (c == ']') {
                ++cur_;
                return arr;
            }
            expect(',');
        }
    }

    Value parse_object(int depth) {
        expect('{');
        Value obj = Value::object();
        skip_ws();
        if (peek() == '}') {
            ++cur_;
            return obj;
        }
        while (true) {
            skip_ws();
            if (peek() != '"') fail("expected object string key");
            std::string key = parse_string();
            skip_ws();
            expect(':');
            Value val = parse_value(depth);
            // Match nlohmann::json last-key-wins semantics for duplicate keys
            bool updated = false;
            for (auto& kv : *obj.obj_val_) {
                if (kv.first == key) {
                    kv.second = std::move(val);
                    updated = true;
                    break;
                }
            }
            if (!updated) {
                obj.obj_val_->emplace_back(std::move(key), std::move(val));
            }
            skip_ws();
            char c = peek();
            if (c == '}') {
                ++cur_;
                return obj;
            }
            expect(',');
        }
    }
};

Value::Value() = default;

Value::~Value() {
    delete arr_val_;
    delete obj_val_;
}

Value::Value(const Value& o)
    : kind_(o.kind_),
      bool_val_(o.bool_val_),
      int_val_(o.int_val_),
      double_val_(o.double_val_),
      str_val_(o.str_val_),
      arr_val_(o.arr_val_ ? new ArrayType(*o.arr_val_) : nullptr),
      obj_val_(o.obj_val_ ? new ObjectType(*o.obj_val_) : nullptr) {}

Value::Value(Value&& o) noexcept
    : kind_(o.kind_),
      bool_val_(o.bool_val_),
      int_val_(o.int_val_),
      double_val_(o.double_val_),
      str_val_(std::move(o.str_val_)),
      arr_val_(o.arr_val_),
      obj_val_(o.obj_val_) {
    o.kind_ = Kind::Null;
    o.arr_val_ = nullptr;
    o.obj_val_ = nullptr;
}

Value& Value::operator=(const Value& o) {
    if (this == &o) return *this;
    Value tmp(o);
    *this = std::move(tmp);
    return *this;
}

Value& Value::operator=(Value&& o) noexcept {
    if (this == &o) return *this;
    delete arr_val_;
    delete obj_val_;
    kind_ = o.kind_;
    bool_val_ = o.bool_val_;
    int_val_ = o.int_val_;
    double_val_ = o.double_val_;
    str_val_ = std::move(o.str_val_);
    arr_val_ = o.arr_val_;
    obj_val_ = o.obj_val_;
    o.kind_ = Kind::Null;
    o.arr_val_ = nullptr;
    o.obj_val_ = nullptr;
    return *this;
}

Value::Value(const char* s) : kind_(Kind::String), str_val_(s ? s : "") {}
Value::Value(std::string s) : kind_(Kind::String), str_val_(std::move(s)) {}

Value Value::array() {
    Value v;
    v.kind_ = Kind::Array;
    v.arr_val_ = new ArrayType();
    return v;
}

Value Value::object() {
    Value v;
    v.kind_ = Kind::Object;
    v.obj_val_ = new ObjectType();
    return v;
}

Value Value::parse(const char* buf, size_t len) {
    if (!buf || len == 0) throw std::runtime_error("empty JSON input");
    Parser p(buf, len);
    return p.parse_root();
}

bool Value::contains(const std::string& key) const {
    if (kind_ != Kind::Object || !obj_val_) return false;
    for (const auto& kv : *obj_val_) {
        if (kv.first == key) return true;
    }
    return false;
}

bool Value::contains(const char* key) const {
    if (kind_ != Kind::Object || !key || !obj_val_) return false;
    for (const auto& kv : *obj_val_) {
        if (kv.first == key) return true;
    }
    return false;
}

size_t Value::size() const {
    if (kind_ == Kind::Array && arr_val_) return arr_val_->size();
    if (kind_ == Kind::Object && obj_val_) return obj_val_->size();
    return 0;
}

const Value& Value::operator[](const std::string& key) const {
    if (kind_ != Kind::Object) throw std::runtime_error("JSON value is not an object");
    if (obj_val_) {
        for (const auto& kv : *obj_val_) {
            if (kv.first == key) return kv.second;
        }
    }
    throw std::runtime_error("JSON key not found: " + key);
}

Value& Value::operator[](const std::string& key) {
    if (kind_ == Kind::Null) kind_ = Kind::Object;
    if (kind_ != Kind::Object) throw std::runtime_error("JSON value is not an object");
    if (!obj_val_) obj_val_ = new ObjectType();
    for (auto& kv : *obj_val_) {
        if (kv.first == key) return kv.second;
    }
    obj_val_->emplace_back(key, Value());
    return obj_val_->back().second;
}

const Value& Value::operator[](const char* key) const {
    if (kind_ != Kind::Object) throw std::runtime_error("JSON value is not an object");
    const char* k = key ? key : "";
    if (obj_val_) {
        for (const auto& kv : *obj_val_) {
            if (kv.first == k) return kv.second;
        }
    }
    throw std::runtime_error(std::string("JSON key not found: ") + k);
}

Value& Value::operator[](const char* key) {
    if (kind_ == Kind::Null) kind_ = Kind::Object;
    if (kind_ != Kind::Object) throw std::runtime_error("JSON value is not an object");
    const char* k = key ? key : "";
    if (!obj_val_) obj_val_ = new ObjectType();
    for (auto& kv : *obj_val_) {
        if (kv.first == k) return kv.second;
    }
    obj_val_->emplace_back(std::string(k), Value());
    return obj_val_->back().second;
}

const Value& Value::operator[](size_t idx) const {
    if (kind_ != Kind::Array || !arr_val_ || idx >= arr_val_->size()) {
        throw std::runtime_error("JSON array index out of bounds");
    }
    return (*arr_val_)[idx];
}

Value& Value::operator[](size_t idx) {
    if (kind_ != Kind::Array || !arr_val_ || idx >= arr_val_->size()) {
        throw std::runtime_error("JSON array index out of bounds");
    }
    return (*arr_val_)[idx];
}

const Value::ArrayType& Value::as_array() const {
    if (kind_ != Kind::Array) throw std::runtime_error("JSON value is not an array");
    if (!arr_val_) {
        static const ArrayType kEmpty;
        return kEmpty;
    }
    return *arr_val_;
}

Value::ArrayType& Value::as_array_mut() {
    if (kind_ == Kind::Null) kind_ = Kind::Array;
    if (kind_ != Kind::Array) throw std::runtime_error("JSON value is not an array");
    if (!arr_val_) arr_val_ = new ArrayType();
    return *arr_val_;
}

int Value::as_int() const {
    int64_t v = as_int64();
    if (v < INT_MIN || v > INT_MAX) {
        throw std::runtime_error("JSON integer out of int range");
    }
    return static_cast<int>(v);
}

int64_t Value::as_int64() const {
    if (kind_ == Kind::Int) return int_val_;
    if (kind_ == Kind::Double) return static_cast<int64_t>(double_val_);
    throw std::runtime_error("JSON value is not a number");
}

float Value::as_float() const {
    return static_cast<float>(as_double());
}

double Value::as_double() const {
    if (kind_ == Kind::Double) return double_val_;
    if (kind_ == Kind::Int) return static_cast<double>(int_val_);
    throw std::runtime_error("JSON value is not a number");
}

const std::string& Value::as_string() const {
    if (kind_ != Kind::String) throw std::runtime_error("JSON value is not a string");
    return str_val_;
}

bool Value::as_bool() const {
    if (kind_ != Kind::Bool) throw std::runtime_error("JSON value is not a boolean");
    return bool_val_;
}

namespace {

void dump_escaped(std::string& out, const std::string& s) {
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned int>(c));
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    out.push_back('"');
}

}  // namespace

void Value::dump_to(std::string& out) const {
    switch (kind_) {
        case Kind::Null: out += "null"; break;
        case Kind::Bool: out += (bool_val_ ? "true" : "false"); break;
        case Kind::Int: {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(int_val_));
            out += buf;
            break;
        }
        case Kind::Double: {
            char buf[64];
            std::snprintf(buf, sizeof(buf), "%.17g", double_val_);
            out += buf;
            break;
        }
        case Kind::String: dump_escaped(out, str_val_); break;
        case Kind::Array:
            out.push_back('[');
            if (arr_val_) {
                for (size_t i = 0; i < arr_val_->size(); ++i) {
                    if (i > 0) out.push_back(',');
                    (*arr_val_)[i].dump_to(out);
                }
            }
            out.push_back(']');
            break;
        case Kind::Object:
            out.push_back('{');
            if (obj_val_) {
                for (size_t i = 0; i < obj_val_->size(); ++i) {
                    if (i > 0) out.push_back(',');
                    dump_escaped(out, (*obj_val_)[i].first);
                    out.push_back(':');
                    (*obj_val_)[i].second.dump_to(out);
                }
            }
            out.push_back('}');
            break;
    }
}

std::string Value::dump() const {
    std::string out;
    dump_to(out);
    return out;
}

}  // namespace mini_json
