// Text config: "key = value" lines, '#' comments, reloaded when the file changes.
#pragma once
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace fht {

class Config {
public:
    // Parse text directly (used by tests and by load()).
    void parse(const std::string& text);

    // Load from a file. Returns false if it can't be read (the previous values are kept).
    bool load(const std::filesystem::path& path);

    // Re-read the file if its modification time changed. Returns true if it reloaded.
    bool reload_if_changed();

    // Typed getters. A missing or unparsable value returns the default (and is noted in warnings()).
    double get_double(const std::string& key, double def) const;
    int get_int(const std::string& key, int def) const;
    bool get_bool(const std::string& key, bool def) const;
    std::string get_string(const std::string& key, const std::string& def) const;
    // Like get_string, with a leading "~/" expanded to $HOME.
    std::string get_path(const std::string& key, const std::string& def) const;

    bool has(const std::string& key) const { return values_.count(key) != 0; }
    // Set a value in code (e.g. one backend telling the backend it uses how it's being used).
    void set(const std::string& key, const std::string& value) { values_[key] = value; }

    // Keys in the file that no getter has asked for (typos, settings from newer versions).
    std::vector<std::string> unknown_keys() const;
    // Parse problems: lines without '=', values of the wrong type.
    const std::vector<std::string>& warnings() const { return warnings_; }

    // Unknown keys and parse problems not handed out before (each once, so callers can check every second and log
    // only what's new). Check a few seconds after start: some settings are only read once devices or models exist.
    std::vector<std::string> unreported_unknown_keys() const;
    std::vector<std::string> unreported_warnings() const;
    // Count the keys a copy has read (a copy handed to another thread) as read here too.
    void note_requested(const Config& other) { requested_.insert(other.requested_.begin(), other.requested_.end()); }

private:
    const std::string* find(const std::string& key) const;

    std::map<std::string, std::string> values_;
    mutable std::set<std::string> requested_;
    mutable std::vector<std::string> warnings_;
    mutable std::set<std::string> reported_;
    std::filesystem::path path_;
    std::filesystem::file_time_type mtime_{};
};

}  // namespace fht
