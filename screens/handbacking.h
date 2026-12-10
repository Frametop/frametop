// What's behind a camera hand: the panels a hand can be in front of, from ft-screens to ft-handview.
//
// With Room View on, the room's own picture already shows your real hands, so a camera hand
// (handcamera.h) drawn there sits on top of the hand it was taken from, a little off it: two
// fingers where one is (user, 2026-12-08: "we're drawing a hand over a hand"). A panel hides the
// room's picture, and there the drawn hand is the only one. So ft-handview draws a camera hand only
// where a panel is behind it, or in front of it, along each eye's line of sight.
//
// ft-screens sends the list on @ft_handview, a changed one at most 20 times a second and the same one
// once a second (Pace): "backing <n>" and 15 numbers a panel: its centre's pose in the standing
// universe, row by row (+x right, +y up, +z out of its front), then its width, height and curve in
// metres (curve: the cylinder's radius, as OpenVR bends a panel toward its front; 0 flat). Its own
// screens, Full Keyboard, and those of SteamVR's panels its rays find past a hand (steampanels.h). ft-handview keeps
// a list kFreshMs: with ft-screens gone, the hands are drawn whole again.
//
// No GPU or SteamVR calls (screens/tests/handbacking_test.cpp).
#pragma once

#include "handcut.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace handbacking {

using Mat = handcut::Mat;

struct Surface {
    Mat pose{};
    float width = 0, height = 0, curve = 0;
};

constexpr char kWord[] = "backing";
constexpr size_t kMax = 48;            // panels in a list (the rest are left out)
constexpr size_t kMaxBytes = 8192;     // ...which fits this (ft-handview's buffer)
constexpr int64_t kFreshMs = 3000;     // a list older than this is no list
constexpr int64_t kChangedMs = 50, kSameMs = 1000;   // how often ft-screens sends one

inline std::string Encode(const std::vector<Surface> &list) {
    const size_t n = std::min(list.size(), kMax);
    std::string out = std::string(kWord) + " " + std::to_string(n);
    char b[32];
    for (size_t i = 0; i < n; ++i) {
        const Surface &s = list[i];
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 4; ++c) out.append(b, size_t(std::snprintf(b, sizeof b, " %.5f", s.pose.m[r][c])));
        for (float v : {s.width, s.height, s.curve}) out.append(b, size_t(std::snprintf(b, sizeof b, " %.5f", v)));
    }
    return out;
}

// False for anything but a whole list of panels with a size (out is left as it was).
inline bool Decode(const char *msg, std::vector<Surface> *out) {
    const size_t word = std::strlen(kWord);
    if (std::strncmp(msg, kWord, word) != 0 || msg[word] != ' ') return false;
    char *end = nullptr;
    const char *at = msg + word;
    const long n = std::strtol(at, &end, 10);
    if (end == at || n < 0 || n > long(kMax)) return false;
    std::vector<Surface> list(static_cast<size_t>(n));
    for (Surface &s : list) {
        float v[15];
        for (float &x : v) {
            at = end;
            x = std::strtof(at, &end);
            if (end == at || !std::isfinite(x)) return false;
        }
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 4; ++c) s.pose.m[r][c] = v[r * 4 + c];
        s.width = v[12], s.height = v[13], s.curve = v[14];
        if (!(s.width > 0) || !(s.height > 0) || s.curve < 0) return false;
    }
    while (*end == ' ' || *end == '\n') ++end;
    if (*end) return false;
    out->swap(list);
    return true;
}

// The panels as triangles in the room (x, y, z a corner, three corners a triangle): a flat one is
// two, a curved one a strip of them along its arc, a step every 4 degrees.
inline void Triangles(const std::vector<Surface> &list, std::vector<float> *xyz) {
    xyz->clear();
    for (const Surface &s : list) {
        const double r = s.curve, h = s.height / 2;
        const int cols = r > 0 ? std::clamp(int(std::ceil(s.width / r / (4 * M_PI / 180))), 1, 90) : 1;
        auto corner = [&](int i, double y) {
            const double u = -s.width / 2 + s.width * i / cols;
            const double x = r > 0 ? r * std::sin(u / r) : u, z = r > 0 ? r * (1 - std::cos(u / r)) : 0;
            for (int k = 0; k < 3; ++k)
                xyz->push_back(float(s.pose.m[k][0] * x + s.pose.m[k][1] * y + s.pose.m[k][2] * z + s.pose.m[k][3]));
        };
        for (int i = 0; i < cols; ++i) {
            corner(i, -h), corner(i + 1, -h), corner(i + 1, h);
            corner(i, -h), corner(i + 1, h), corner(i, h);
        }
    }
}

// When ft-screens sends its list.
struct Pace {
    std::string last;
    int64_t atMs = INT64_MIN / 2;
    bool Due(const std::string &msg, int64_t nowMs) {
        if (nowMs - atMs < (msg == last ? kSameMs : kChangedMs)) return false;
        last = msg, atMs = nowMs;
        return true;
    }
};

// ft-handview's side: the last list and its triangles, while it's fresh.
class Behind {
public:
    bool Take(const char *msg, int64_t nowMs) {
        if (!Decode(msg, &list_)) return false;
        Triangles(list_, &xyz_);
        atMs_ = nowMs;
        return true;
    }
    bool fresh(int64_t nowMs) const { return nowMs - atMs_ <= kFreshMs; }
    size_t panels() const { return list_.size(); }
    const std::vector<float> &triangles() const { return xyz_; }

private:
    std::vector<Surface> list_;
    std::vector<float> xyz_;
    int64_t atMs_ = INT64_MIN / 2;
};

}  // namespace handbacking
