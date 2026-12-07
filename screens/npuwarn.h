// Whether NPU hand tracking is on but the NPU isn't tracking (user, 2026-12-07: "set the palm menu to
// show and warn the user if they have the NPU tracking turned on when the NPU isn't tracking"). ft-hands
// says so in /run/user/UID/frametop-hands/npu (hands/track/main.cpp, NpuSession::status): rewritten every
// 2 s while HANDS_NPU is on, "cpu " and why while its landmarks fall back to the CPU. No file, an old one
// (no tracker) or any other word: no warning. The palm menu's header shows it (vrquick.cpp).
#pragma once

#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace npuwarn {

constexpr double kStale = 10;   // s: ft-hands rewrites it every 2

// What a status file's text means: whether to warn, and why (ft-hands' words) into *why.
inline bool Parse(const std::string &text, std::string *why) {
    if (text.compare(0, 4, "cpu ") != 0) return false;
    if (why) *why = text.substr(4, text.find('\n') == std::string::npos ? std::string::npos : text.find('\n') - 4);
    return true;
}

// Reads it at most once a second (now_ms: any steady clock); the last answer between.
class Watch {
public:
    bool Off(int64_t now_ms) {
        if (now_ms - readMs_ < 1000 && readMs_ >= 0) return off_;
        readMs_ = now_ms;
        const std::string path = "/run/user/" + std::to_string(getuid()) + "/frametop-hands/npu";
        struct stat st;
        std::string text;
        if (stat(path.c_str(), &st) == 0 && std::difftime(std::time(nullptr), st.st_mtime) < kStale)
            if (std::FILE *f = std::fopen(path.c_str(), "r")) {
                char buf[256];
                const size_t n = std::fread(buf, 1, sizeof buf - 1, f);
                std::fclose(f);
                text.assign(buf, n);
            }
        std::string why;
        const bool off = Parse(text, &why);
        if (off != off_ || why != why_)
            std::printf(off ? "palm Quick Access: NPU hand tracking is on, but the CPU tracks (%s)\n"
                            : "palm Quick Access: no NPU warning%s\n",
                        off ? why.c_str() : "");
        off_ = off, why_ = why;
        return off_;
    }

private:
    int64_t readMs_ = -1;
    bool off_ = false;
    std::string why_;
};

}  // namespace npuwarn
