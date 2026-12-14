// A hand's square in front of the shared space's sheet. SteamVR's compositor tests overlays against
// each other by depth, pixel by pixel, as the flat things they are, whatever their sort order
// (hands/rendered-hands.md): a hand reaching past the plane the sheet stands in was gone behind its
// picture, over a table as well as under it. So such a hand's square is drawn nearer the eyes, and
// smaller by as much: each eye's picture of the hand is drawn for where its square is, so the hand
// is seen where it was. What of it the space's things hide, handsolids.h says.
//
// No GPU or SteamVR calls (screens/tests/handfront-test.cpp).
#pragma once

#include "handmesh.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace handfront {

// A plane the sheet stands in: a point of it, and the way out of it, toward the eyes.
struct Plane {
    float at[3] = {}, out[3] = {};
};

constexpr double kBefore = 0.015;   // m: the square's corners are this far in front, at least (a glide moves it a little)
constexpr double kNearest = 0.12;   // m from between the eyes: it isn't drawn nearer

// How far `p` is in front of a plane.
inline double Before(const Plane &s, const double p[3]) {
    double d = 0;
    for (int i = 0; i < 3; ++i) d += (p[i] - s.at[i]) * s.out[i];
    return d;
}

// How far to bring the square nearer, in front of every one of the planes the eyes are in front of:
// what part of its distance it's to be at (1: all of it, as it is).
//
// At a part `k` of its distance from between the eyes, each eye sees the hand on it as far over as
// that eye is to its side, 1 - k of that: so it's the hand's own size there, and that much more.
inline double Need(const handmesh::Quad &q, const double eyes[2][3], const std::vector<Plane> &planes) {
    double mid[3], apart = 0, k = 1;
    for (int i = 0; i < 3; ++i) mid[i] = (eyes[0][i] + eyes[1][i]) / 2, apart += (eyes[0][i] - eyes[1][i]) * (eyes[0][i] - eyes[1][i]);
    apart = std::sqrt(apart);
    for (const Plane &s : planes) {
        if (Before(s, mid) <= 2 * kBefore) continue;
        for (int c = 0; c < 4; ++c) {
            double here[3], eye[3];   // a corner where it is, and as it'd be all the way to the eyes
            for (int i = 0; i < 3; ++i) {
                const double way = ((c & 1 ? 1 : -1) * q.pose.m[i][0] + (c & 2 ? 1 : -1) * q.pose.m[i][1]) / 2;
                here[i] = q.pose.m[i][3] + way * q.size, eye[i] = mid[i] + way * apart;
            }
            const double far = Before(s, here), near = Before(s, eye);
            if (far < kBefore && near > far) k = std::min(k, (near - kBefore) / (near - far));
        }
    }
    if (k >= 1 || q.distance <= kNearest) return 1;
    return std::max(k, kNearest / q.distance);
}

// Draws the square at part `k` of its distance (Need's). What part it's at then.
inline double Apply(handmesh::Quad &q, const double eyes[2][3], double k) {
    if (k >= 1 || q.distance <= kNearest) return 1;
    k = std::max(k, kNearest / q.distance);
    double mid[3], apart = 0;
    for (int i = 0; i < 3; ++i) mid[i] = (eyes[0][i] + eyes[1][i]) / 2, apart += (eyes[0][i] - eyes[1][i]) * (eyes[0][i] - eyes[1][i]);
    apart = std::sqrt(apart);
    for (int i = 0; i < 3; ++i) q.pose.m[i][3] = float(mid[i] + (q.pose.m[i][3] - mid[i]) * k);
    q.size = q.size * k + apart * (1 - k), q.distance *= k;
    q.nearer *= k;
    return k;
}

inline double Bring(handmesh::Quad &q, const double eyes[2][3], const std::vector<Plane> &planes) {
    return Apply(q, eyes, Need(q, eyes, planes));
}

// A hand's part, held steady. The space's detail window stands where the eyes look and moves several
// times a second, and the plane it left stays a moment (handsolids::List): brought in front of each in
// turn, a hand's square stepped nearer and back with it, and the hand was seen to jitter (2026-12-14,
// FishSlopAR). So a hand comes nearer at once, as far as it must, and goes back only once it hasn't
// needed to be that near for kHoldNs, kEasePerS of its distance a second.
struct Steady {
    static constexpr int64_t kHoldNs = 500'000'000;
    static constexpr double kEasePerS = 0.5;
    double k = 1;
    int64_t neededNs = INT64_MIN / 2, lastNs = INT64_MIN / 2;
    double Next(double need, int64_t nowNs) {
        const double dt = std::clamp((nowNs - lastNs) / 1e9, 0.0, 0.1);
        lastNs = nowNs;
        if (need <= k) return neededNs = nowNs, k = need;
        if (nowNs - neededNs >= kHoldNs) k = std::min(need, k + kEasePerS * dt);
        return k;
    }
};

}  // namespace handfront
