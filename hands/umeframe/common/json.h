// Minimal JSON reader (objects, arrays, numbers, strings, true/false/null). Enough for calibration files; no
// dependencies. Not for untrusted input of unbounded size.
#pragma once
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace fht::json {

struct Value {
    enum class Type { Null, Bool, Number, String, Array, Object } type = Type::Null;
    bool b = false;
    double num = 0;
    std::string str;
    std::vector<Value> arr;
    std::map<std::string, Value> obj;

    bool is_object() const { return type == Type::Object; }
    bool is_array() const { return type == Type::Array; }
    bool is_number() const { return type == Type::Number; }
    // Lookups that never throw: a missing key gives a Null value.
    const Value& operator[](const std::string& key) const;
    const Value& operator[](size_t i) const;
    size_t size() const { return type == Type::Array ? arr.size() : (type == Type::Object ? obj.size() : 0); }
    double number(double def = 0) const { return type == Type::Number ? num : def; }
    std::string string(const std::string& def = "") const { return type == Type::String ? str : def; }
};

// Returns false + error (with byte offset) on malformed input.
bool parse(const std::string& text, Value& out, std::string& error);
bool parse_file(const std::string& path, Value& out, std::string& error);

}  // namespace fht::json
