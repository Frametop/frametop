// The stick of a controller that holds a panel (user, 2026-12-26): left and right turn the panel
// sideways round its own centre, smoothly, the faster the farther it's pushed; up and down push and
// pull it, by SteamVR's wheel (Push). The stronger direction has the stick, so a push that leans a
// little doesn't turn. The input relay reads the stick (input/holdstick.py: SteamVR's laser gives a
// panel only the wheel's whole notches). Header only, no OpenVR: screens/tests/holdturn-test.cpp.
#pragma once

#include "posemath.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace holdturn {

constexpr double kRest = 0.2;          // a stick this near its middle turns nothing
constexpr double kFastest = 90;        // degrees a second, pushed all the way
constexpr int64_t kStaleMs = 350;      // the relay says it again each 100 ms (holdstick.py's REPEAT)
constexpr double kLongestTick = 0.05;  // s: a stall turns it no farther than this

struct Stick {
    bool right = false;   // whose
    double x = 0, y = 0;  // -1 to 1
    int64_t atMs = -kStaleMs;
};

// "left|right X Y", after the relay's "holdstick ".
inline bool Parse(const char *words, Stick *out) {
    char side[8], more;
    double x, y;
    if (std::sscanf(words, "%7s %lf %lf %c", side, &x, &y, &more) != 3 || !std::isfinite(x) || !std::isfinite(y)) return false;
    const bool right = !std::strcmp(side, "right");
    if (!right && std::strcmp(side, "left")) return false;
    out->right = right, out->x = std::clamp(x, -1.0, 1.0), out->y = std::clamp(y, -1.0, 1.0);
    return true;
}

// Pushed more sideways than up or down: it turns, and SteamVR's wheel doesn't push.
inline bool Sideways(const Stick &s, int64_t nowMs) {
    return nowMs - s.atMs < kStaleMs && std::fabs(s.x) > kRest && std::fabs(s.x) > std::fabs(s.y);
}

// Radians to turn in this tick of `seconds`: gentle near the middle.
inline double Turn(const Stick &s, int64_t nowMs, double seconds) {
    if (!Sideways(s, nowMs)) return 0;
    const double far = (std::fabs(s.x) - kRest) / (1 - kRest);
    return std::copysign(far * far * kFastest * M_PI / 180 * std::clamp(seconds, 0.0, kLongestTick), s.x);
}

// The panel turned by `angle` round the upright line through its centre: its face goes to its
// viewer's right for an angle over 0. Its height and lean stay.
template <class M>
M Turned(const M &panel, double angle) {
    M turn = posemath::Identity<M>();
    turn.m[0][0] = turn.m[2][2] = float(std::cos(angle));
    turn.m[0][2] = float(std::sin(angle)), turn.m[2][0] = -turn.m[0][2];
    M out = posemath::Mul(turn, panel);
    for (int k = 0; k < 3; ++k) out.m[k][3] = panel.m[k][3];
    return out;
}

}  // namespace holdturn
