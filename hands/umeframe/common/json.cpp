#include "common/json.h"

#include <cstdlib>
#include <fstream>
#include <sstream>

namespace fht::json {

namespace {

const Value& null_value() {
    static const Value v;
    return v;
}

struct Parser {
    const std::string& s;
    size_t i = 0;
    std::string err;
    int depth = 0;

    void ws() {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\n' || s[i] == '\r' || s[i] == '\t')) ++i;
    }
    bool fail(const std::string& m) {
        if (err.empty()) err = m + " at byte " + std::to_string(i);
        return false;
    }
    bool lit(const char* w) {
        size_t n = std::char_traits<char>::length(w);
        if (s.compare(i, n, w) != 0) return false;
        i += n;
        return true;
    }
    bool str(std::string& out) {
        if (s[i] != '"') return fail("expected string");
        ++i;
        while (i < s.size() && s[i] != '"') {
            char c = s[i++];
            if (c != '\\') {
                out += c;
                continue;
            }
            if (i >= s.size()) break;
            char e = s[i++];
            switch (e) {
                case 'n': out += '\n'; break;
                case 't': out += '\t'; break;
                case 'r': out += '\r'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'u': {  // keep ASCII, replace the rest (calibration files are ASCII)
                    if (i + 4 > s.size()) return fail("bad \\u escape");
                    unsigned code = static_cast<unsigned>(std::strtoul(s.substr(i, 4).c_str(), nullptr, 16));
                    out += code < 0x80 ? static_cast<char>(code) : '?';
                    i += 4;
                    break;
                }
                default: out += e;
            }
        }
        if (i >= s.size()) return fail("unterminated string");
        ++i;
        return true;
    }
    bool value(Value& v) {
        if (++depth > 64) return fail("nested too deeply");
        ws();
        if (i >= s.size()) return fail("unexpected end");
        char c = s[i];
        bool ok = true;
        if (c == '{') {
            v.type = Value::Type::Object;
            ++i;
            ws();
            if (i < s.size() && s[i] == '}') {
                ++i;
            } else {
                for (;;) {
                    ws();
                    std::string key;
                    if (!str(key)) { ok = false; break; }
                    ws();
                    if (i >= s.size() || s[i] != ':') { ok = fail("expected ':'"); break; }
                    ++i;
                    if (!value(v.obj[key])) { ok = false; break; }
                    ws();
                    if (i < s.size() && s[i] == ',') { ++i; continue; }
                    if (i < s.size() && s[i] == '}') { ++i; break; }
                    ok = fail("expected ',' or '}'");
                    break;
                }
            }
        } else if (c == '[') {
            v.type = Value::Type::Array;
            ++i;
            ws();
            if (i < s.size() && s[i] == ']') {
                ++i;
            } else {
                for (;;) {
                    v.arr.emplace_back();
                    if (!value(v.arr.back())) { ok = false; break; }
                    ws();
                    if (i < s.size() && s[i] == ',') { ++i; continue; }
                    if (i < s.size() && s[i] == ']') { ++i; break; }
                    ok = fail("expected ',' or ']'");
                    break;
                }
            }
        } else if (c == '"') {
            v.type = Value::Type::String;
            ok = str(v.str);
        } else if (lit("true")) {
            v.type = Value::Type::Bool;
            v.b = true;
        } else if (lit("false")) {
            v.type = Value::Type::Bool;
        } else if (lit("null")) {
            v.type = Value::Type::Null;
        } else if (c == '-' || (c >= '0' && c <= '9')) {
            const char* start = s.c_str() + i;
            char* end = nullptr;
            v.num = std::strtod(start, &end);
            if (end == start) ok = fail("bad number");
            i += static_cast<size_t>(end - start);
            v.type = Value::Type::Number;
        } else if (lit("NaN") || lit("Infinity") || lit("-Infinity")) {  // some writers emit these
            v.type = Value::Type::Number;
            v.num = 0;
        } else {
            ok = fail(std::string("unexpected '") + c + "'");
        }
        --depth;
        return ok;
    }
};

}  // namespace

const Value& Value::operator[](const std::string& key) const {
    if (type != Type::Object) return null_value();
    auto it = obj.find(key);
    return it == obj.end() ? null_value() : it->second;
}

const Value& Value::operator[](size_t idx) const {
    return type == Type::Array && idx < arr.size() ? arr[idx] : null_value();
}

bool parse(const std::string& text, Value& out, std::string& error) {
    Parser p{text, 0, {}, 0};
    out = Value{};
    if (!p.value(out)) {
        error = p.err;
        return false;
    }
    p.ws();
    if (p.i != text.size()) {
        error = "trailing characters at byte " + std::to_string(p.i);
        return false;
    }
    return true;
}

bool parse_file(const std::string& path, Value& out, std::string& error) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        error = "can't read " + path;
        return false;
    }
    std::stringstream ss;
    ss << f.rdbuf();
    if (!parse(ss.str(), out, error)) {
        error = path + ": " + error;
        return false;
    }
    return true;
}

}  // namespace fht::json
