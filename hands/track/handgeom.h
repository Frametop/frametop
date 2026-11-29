// A fitted hand as capsules: each finger bone is a segment between two landmarks with a radius.
// How far two fingers' capsules reach into each other, for the impossible-pose measures
// (moteval.h) and for keeping fingers out of each other.
#pragma once

#include "geom.h"

#include <algorithm>
#include <cmath>

namespace handgeom {

// The bones that can run into each other: every finger's three, and the thumb's last two (its
// first lies in the palm, beside the index knuckle). a, b: landmarks; finger: 0 thumb .. 4 little.
struct Bone {
    int a, b, finger;
};
inline constexpr Bone kBones[14] = {{2, 3, 0},    {3, 4, 0},                    // thumb
                                    {5, 6, 1},    {6, 7, 1},    {7, 8, 1},      // index
                                    {9, 10, 2},   {10, 11, 2},  {11, 12, 2},    // middle
                                    {13, 14, 3},  {14, 15, 3},  {15, 16, 3},    // ring
                                    {17, 18, 4},  {18, 19, 4},  {19, 20, 4}};   // little

// The closest points of segments p1-q1 and p2-q2: s and t along each (0..1). Returns their distance.
inline double seg_seg(V3 p1, V3 q1, V3 p2, V3 q2, double *s_out = nullptr, double *t_out = nullptr) {
    const V3 d1 = q1 - p1, d2 = q2 - p2, r = p1 - p2;
    const double a = dot(d1, d1), e = dot(d2, d2), f = dot(d2, r);
    double s = 0, t = 0;
    if (a <= 1e-12 && e <= 1e-12) {
    } else if (a <= 1e-12) {
        t = std::clamp(f / e, 0.0, 1.0);
    } else {
        const double c = dot(d1, r);
        if (e <= 1e-12) {
            s = std::clamp(-c / a, 0.0, 1.0);
        } else {
            const double b = dot(d1, d2), den = a * e - b * b;
            s = den > 1e-12 ? std::clamp((b * f - c * e) / den, 0.0, 1.0) : 0.0;
            t = (b * s + f) / e;
            if (t < 0) t = 0, s = std::clamp(-c / a, 0.0, 1.0);
            else if (t > 1) t = 1, s = std::clamp((b - c) / a, 0.0, 1.0);
        }
    }
    if (s_out) *s_out = s;
    if (t_out) *t_out = t;
    return norm((p1 + d1 * s) - (p2 + d2 * t));
}

// A bone's radius: its far joint's (Fit::radius), the thinner end.
inline double bone_radius(const Bone &b, const double radius[21]) { return radius[b.b]; }

// How near two bones' axes can come. Fit::radius is a rough, generous collider (17 mm across a
// fingertip), neighbouring fingers lie against each other and flesh gives, so between fingers it
// is 0.6 of the radii's sum (about 10 mm; fingers held together measure 14 and up). A thumb's
// tip goes pad to pad with a fingertip in a pinch, their landmarks under a centimetre apart: 0.35
// (about 6 mm).
inline double nearest_allowed(const Bone &a, const Bone &b, const double radius[21]) {
    return (bone_radius(a, radius) + bone_radius(b, radius)) * (a.finger == 0 || b.finger == 0 ? 0.35 : 0.6);
}

// Two bones of different fingers nearer than they can be.
struct Contact {
    int i = -1, j = -1;    // kBones indices (i < j)
    double s = 0, t = 0;   // where along each
    double depth = 0;      // m nearer than nearest_allowed
};

// The pair furthest inside each other (depth 0 and i < 0 when none is). thumb: pairs with the
// thumb count too. skip: pairs of fingers to pass over, skip[a][b] with a < b.
inline Contact deepest_contact(const V3 pts[21], const double radius[21], bool thumb = true, const bool skip[5][5] = nullptr) {
    Contact best;
    for (int i = thumb ? 0 : 2; i < 14; ++i)
        for (int j = i + 1; j < 14; ++j) {
            const Bone &a = kBones[i], &b = kBones[j];
            if (a.finger == b.finger || (skip && skip[a.finger][b.finger])) continue;
            double s, t;
            const double d = seg_seg(pts[a.a], pts[a.b], pts[b.a], pts[b.b], &s, &t);
            const double depth = nearest_allowed(a, b, radius) - d;
            if (depth > best.depth) best = {i, j, s, t, depth};
        }
    return best;
}

}   // namespace handgeom
