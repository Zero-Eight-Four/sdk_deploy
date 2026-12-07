#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace mini_json {

class Value {
public:
    enum class Kind : uint8_t { Null, Bool, Int, Double, String, Array, Object };
    using ArrayType = std::vector<Value>;
    using ObjectType = std::vector<std::pair<std::string, Value>>;

    Value() = default;
    Value(std::nullptr_t) : kind_(Kind::Null) {}
    Value(bool b) : kind_(Kind::Bool), bool_val_(b) {}
    Value(int v) : kind_(Kind::Int), int_val_(v) {}
    Value(int64_t v) : kind_(Kind::Int), int_val_(v) {}
    Value(double v) : kind_(Kind::Double), double_val_(v) {}
    Value(const char* s) : kind_(Kind::String), str_val_(s ? s : "") {}
    Value(std::string s) : kind_(Kind::String), str_val_(std::move(s)) {}

    static Value array() {
        Value v;
        v.kind_ = Kind::Array;
        return v;
    }

    static Value object() {
        Value v;
        v.kind_ = Kind::Object;
        return v;
    }

    static Value parse(const char* buf, size_t len);
    static Value parse(const std::string& s) { return parse(s.data(), s.size()); }

    Kind kind() const { return kind_; }
    bool is_null() const { return kind_ == Kind::Null; }
    bool is_bool() const { return kind_ == Kind::Bool; }
    bool is_number_integer() const { return kind_ == Kind::Int; }
    bool is_number() const { return kind_ == Kind::Int || kind_ == Kind::Double; }
    bool is_string() const { return kind_ == Kind::String; }
    bool is_array() const { return kind_ == Kind::Array; }
    bool is_object() const { return kind_ == Kind::Object; }

    bool contains(const std::string& key) const;
    size_t size() const;

    const Value& operator[](const std::string& key) const;
    Value& operator[](const std::string& key);
    Value& operator[](const char* key) { return operator[](std::string(key)); }
    const Value& operator[](const char* key) const { return operator[](std::string(key)); }
    const Value& operator[](size_t idx) const;
    const Value& operator[](int idx) const { return operator[](static_cast<size_t>(idx)); }
    Value& operator[](size_t idx);
    Value& operator[](int idx) { return operator[](static_cast<size_t>(idx)); }

    const ArrayType& as_array() const;
    ArrayType& as_array_mut();

    int as_int() const;
    int64_t as_int64() const;
    float as_float() const;
    double as_double() const;
    const std::string& as_string() const;
    bool as_bool() const;

    template <typename T>
    T get() const;

    std::string dump() const;

private:
    Kind kind_ = Kind::Null;
    bool bool_val_ = false;
    int64_t int_val_ = 0;
    double double_val_ = 0.0;
    std::string str_val_;
    ArrayType arr_val_;
    ObjectType obj_val_;

    friend class Parser;
};

template <>
inline int Value::get<int>() const {
    return as_int();
}
template <>
inline int64_t Value::get<int64_t>() const {
    return as_int64();
}
template <>
inline float Value::get<float>() const {
    return as_float();
}
template <>
inline double Value::get<double>() const {
    return as_double();
}
template <>
inline std::string Value::get<std::string>() const {
    return as_string();
}
template <>
inline bool Value::get<bool>() const {
    return as_bool();
}

}  // namespace mini_json
