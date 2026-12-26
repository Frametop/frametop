// Keep in View remembered for an app's panels (user, 2026-12-26: a game "simply lacks it", and playing in a
// car needs it): what vrviewpin.cpp keeps of one under its app's key, and which of an app's windows get it.
// Header only, no OpenVR, so its test runs anywhere (screens/tests/viewpin-test.cpp).
#pragma once

#include <cmath>
#include <cstdio>
#include <string>

namespace viewpin {

// Where a panel was in view: its width, and its pose from the head (3x4, OpenVR's layout). `level`: from
// the head's level frame (levelpin.h), for a pin that follows level or walking; false: from the headset.
struct Place {
    double metres = 0;
    bool level = false;
    float rel[3][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, -1}};
};

constexpr double kFarthest = 15;   // metres from the head: further is no place a panel was put

inline std::string Text(const Place &p) {
    char b[320];
    int n = std::snprintf(b, sizeof b, "%s %.4f", p.level ? "level" : "head", p.metres);
    for (const auto &row : p.rel)
        for (const float v : row) n += std::snprintf(b + n, sizeof b - size_t(n), " %.5f", double(v));
    return b;
}

// False for anything else, "off" (taken out of view again) included.
inline bool Parse(const std::string &text, Place *out) {
    Place p;
    char kind[8] = "", extra = 0;
    float *r = &p.rel[0][0];
    if (std::sscanf(text.c_str(), "%7s %lf %f %f %f %f %f %f %f %f %f %f %f %f %c", kind, &p.metres, r, r + 1, r + 2, r + 3, r + 4,
                    r + 5, r + 6, r + 7, r + 8, r + 9, r + 10, r + 11, &extra) != 14)
        return false;
    p.level = std::string(kind) == "level";
    if (!p.level && std::string(kind) != "head") return false;
    if (!(p.metres > 0.01 && p.metres < 50)) return false;
    double off = 0;
    for (const auto &row : p.rel) {
        double len = 0;
        for (int c = 0; c < 3; ++c) len += double(row[c]) * row[c];
        if (!(std::fabs(len - 1) < 0.01)) return false;   // (not a turn: a hand-edited file)
        off += double(row[3]) * row[3];
    }
    if (!(off < kFarthest * kFarthest)) return false;
    *out = p;
    return true;
}

// Does a window whose app was kept in view open there? Not one the user just floated off the desktop
// (that stays in the room, as a tiled app's does), nor a second window while one is there: they'd stack.
inline bool Opens(bool remembered, bool floatedByUser, bool anotherInView) {
    return remembered && !floatedByUser && !anotherInView;
}

}  // namespace viewpin
