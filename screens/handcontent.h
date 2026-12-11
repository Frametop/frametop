// What else is behind a camera hand: what the shared space (space/) draws in the room, from
// ft-space to ft-handview. It's as handbacking.h has ft-screens' panels, whose list goes by
// rectangles; the shared space's things have shapes of their own, so it tells their outlines.
//
// ft-space sends on @ft_handview "content <n>", and for each outline how many points it has and
// their x, y and z, metres in the standing universe. An outline is a convex shape, as one of the
// eyes sees it: a drawn hand shows within it, whatever its distance, as in front of a panel. It
// sends those round the hands, as they change and at least every kSameMs while there are any;
// a list is good for kFreshMs.
//
// No GPU or SteamVR calls (screens/tests/handbacking-test.cpp).
#pragma once

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace handcontent {

using Outline = std::vector<float>;   // x, y, z a point

constexpr char kWord[] = "content";
constexpr size_t kMost = 1200;           // points in a list (outlines past that are left out)
constexpr size_t kMaxBytes = 48 * 1024;  // ...which fit this (ft-handview's buffer)
constexpr float kFarthest = 1000;        // metres
constexpr int64_t kSameMs = 300, kFreshMs = 1000;

inline std::string Encode(const std::vector<Outline> &list) {
    size_t n = 0, points = 0;
    while (n < list.size() && points + list[n].size() / 3 <= kMost) points += list[n++].size() / 3;
    std::string out = std::string(kWord) + " " + std::to_string(n);
    char b[32];
    for (size_t i = 0; i < n; ++i) {
        out += " " + std::to_string(list[i].size() / 3);
        for (float v : list[i]) out.append(b, size_t(std::snprintf(b, sizeof b, " %.4f", v)));
    }
    return out;
}

// The outlines as triangles (x, y, z a corner, three corners a triangle). False for anything but
// a whole list (`xyz` is left as it was).
inline bool Decode(const char *msg, std::vector<float> *xyz) {
    const size_t word = std::strlen(kWord);
    if (std::strncmp(msg, kWord, word) != 0 || msg[word] != ' ') return false;
    char *end = const_cast<char *>(msg) + word;
    auto whole = [&](long least, long most, long *out) {
        const char *at = end;
        *out = std::strtol(at, &end, 10);
        return end != at && *out >= least && *out <= most;
    };
    long n, m;
    if (!whole(0, long(kMost), &n)) return false;
    std::vector<float> got, p;
    size_t points = 0;
    for (long i = 0; i < n; ++i) {
        if (!whole(3, long(kMost), &m) || (points += size_t(m)) > kMost) return false;
        p.resize(size_t(m) * 3);
        for (float &v : p) {
            const char *at = end;
            v = std::strtof(at, &end);
            if (end == at || !(std::fabs(v) <= kFarthest)) return false;
        }
        for (size_t k = 1; k + 1 < size_t(m); ++k)
            for (size_t c : {size_t(0), k, k + 1}) got.insert(got.end(), &p[c * 3], &p[c * 3] + 3);
    }
    while (*end == ' ' || *end == '\n') ++end;
    if (*end) return false;
    xyz->swap(got);
    return true;
}

// ft-handview's side: the last list, while it's fresh.
class Content {
public:
    bool Take(const char *msg, int64_t nowMs) {
        if (!Decode(msg, &xyz_)) return false;
        count_ = std::atoi(msg + std::strlen(kWord)), atMs_ = nowMs;
        return true;
    }
    bool fresh(int64_t nowMs) const { return nowMs - atMs_ <= kFreshMs; }
    int count() const { return count_; }   // outlines
    // Its triangles, onto the end of `xyz`. False: there are none.
    bool Add(int64_t nowMs, std::vector<float> *xyz) const {
        if (xyz_.empty() || !fresh(nowMs)) return false;
        xyz->insert(xyz->end(), xyz_.begin(), xyz_.end());
        return true;
    }

private:
    std::vector<float> xyz_;
    int count_ = 0;
    int64_t atMs_ = INT64_MIN / 2;
};

}  // namespace handcontent
