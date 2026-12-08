#include "config.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace fht {
namespace {

std::string trim(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
    return s;
}

}  // namespace

void Config::parse(const std::string& text) {
    values_.clear();
    warnings_.clear();
    std::istringstream in(text);
    std::string line;
    int n = 0;
    while (std::getline(in, line)) {
        ++n;
        // Inline comments: " # ..." (a '#' preceded by whitespace) or a line starting with '#'.
        for (size_t i = 0; i < line.size(); ++i) {
            if (line[i] == '#' && (i == 0 || std::isspace(static_cast<unsigned char>(line[i - 1])))) {
                line.resize(i);
                break;
            }
        }
        line = trim(line);
        if (line.empty()) continue;
        size_t eq = line.find('=');
        if (eq == std::string::npos) {
            warnings_.push_back("line " + std::to_string(n) + ": no '=' in \"" + line + "\"");
            continue;
        }
        std::string key = trim(line.substr(0, eq));
        std::string value = trim(line.substr(eq + 1));
        if (key.empty()) {
            warnings_.push_back("line " + std::to_string(n) + ": empty key");
            continue;
        }
        values_[key] = value;  // later lines win
    }
}

bool Config::load(const std::filesystem::path& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::stringstream ss;
    ss << f.rdbuf();
    parse(ss.str());
    path_ = path;
    std::error_code ec;
    mtime_ = std::filesystem::last_write_time(path, ec);
    return true;
}

bool Config::reload_if_changed() {
    if (path_.empty()) return false;
    std::error_code ec;
    auto t = std::filesystem::last_write_time(path_, ec);
    if (ec || t == mtime_) return false;
    return load(path_);
}

const std::string* Config::find(const std::string& key) const {
    requested_.insert(key);
    auto it = values_.find(key);
    return it == values_.end() ? nullptr : &it->second;
}

double Config::get_double(const std::string& key, double def) const {
    const std::string* v = find(key);
    if (!v) return def;
    char* end = nullptr;
    double d = std::strtod(v->c_str(), &end);
    if (end == v->c_str() || *end != '\0') {
        warnings_.push_back(key + ": \"" + *v + "\" is not a number, using " + std::to_string(def));
        return def;
    }
    return d;
}

int Config::get_int(const std::string& key, int def) const {
    const std::string* v = find(key);
    if (!v) return def;
    char* end = nullptr;
    long l = std::strtol(v->c_str(), &end, 10);
    if (end == v->c_str() || *end != '\0') {
        warnings_.push_back(key + ": \"" + *v + "\" is not a whole number, using " + std::to_string(def));
        return def;
    }
    return static_cast<int>(l);
}

bool Config::get_bool(const std::string& key, bool def) const {
    const std::string* v = find(key);
    if (!v) return def;
    std::string s = lower(*v);
    if (s == "1" || s == "true" || s == "yes" || s == "on") return true;
    if (s == "0" || s == "false" || s == "no" || s == "off") return false;
    warnings_.push_back(key + ": \"" + *v + "\" is not 0/1, using " + (def ? "1" : "0"));
    return def;
}

std::string Config::get_string(const std::string& key, const std::string& def) const {
    const std::string* v = find(key);
    return v ? *v : def;
}

std::string Config::get_path(const std::string& key, const std::string& def) const {
    std::string p = get_string(key, def);
    if (p.rfind("~/", 0) == 0) {
        const char* home = std::getenv("HOME");
        if (home) p = std::string(home) + p.substr(1);
    }
    return p;
}

std::vector<std::string> Config::unknown_keys() const {
    std::vector<std::string> out;
    for (const auto& [k, v] : values_)
        if (!requested_.count(k)) out.push_back(k);
    return out;
}

std::vector<std::string> Config::unreported_unknown_keys() const {
    std::vector<std::string> out;
    for (const auto& k : unknown_keys())
        if (reported_.insert("key:" + k).second) out.push_back(k);
    return out;
}

std::vector<std::string> Config::unreported_warnings() const {
    std::vector<std::string> out;
    for (const auto& w : warnings_)
        if (reported_.insert("warn:" + w).second) out.push_back(w);
    return out;
}

}  // namespace fht
