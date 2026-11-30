// The room each panel's resize band has past its edges and corners (bandclear.h has the rule and why):
// every tick, where the other panels shown are on each panel's surface, each along the head's line
// through its corners. A laser starts at a hand, not at the head, so a panel nearer or further than this
// one is a little off on it; the half of a gap each band leaves the other's takes that up. And a laser
// that is on another panel is that panel's: it lights none of this one's edges or corners.
#include "vrpanel.h"

#include <cmath>
#include <vector>

namespace ftvr {
namespace {

// Further than this panel's surface by this much, along the head's line through each of its corners: behind it.
constexpr double kBehind = 0.03;
// The band left over a panel behind, in grips (as the bar's and the glow's sizes: by the panel's size and distance).
constexpr double kThinGrips = 0.5;

// A ray from `from` through `to` as a laser's pose, its start and its -z (all RayOnSurface reads), and its length.
Mat Ray(const double from[3], const double to[3], double *length) {
    Mat m = Identity();
    const double d[3] = {to[0] - from[0], to[1] - from[1], to[2] - from[2]};
    *length = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    for (int i = 0; i < 3; ++i) m.m[i][3] = float(from[i]), m.m[i][2] = float(*length > 0 ? -d[i] / *length : 0);
    return m;
}

// Panel o on s's surface: the rectangle round its corners there. False when a corner's line never meets
// the surface (a panel off to the side of a curved one, or behind the head): it leaves the band as it is.
bool Footprint(const Screen &s, const Mat &p, const Screen &o, const double eye[3], bandclear::Other *out) {
    Mat op;
    if (!ScreenPose(o, &op)) return false;
    const double w = o.metres / 2, h = o.heightMetres() / 2;
    bandclear::Other r{1e9, -1e9, 1e9, -1e9, true};
    for (double cu : {-w, w})
        for (double cv : {-h, h}) {
            const Mat c = Mul(op, OnSurface(o, cu, cv, 0));
            const double at[3] = {c.m[0][3], c.m[1][3], c.m[2][3]};
            double far, near, u, v;
            const Mat ray = Ray(eye, at, &far);
            if (far < 1e-3 || !RayOnSurface(s, p, ray, &u, &v, &near)) return false;
            r.u0 = std::min(r.u0, u), r.u1 = std::max(r.u1, u), r.v0 = std::min(r.v0, v), r.v1 = std::max(r.v1, v);
            if (far - near <= kBehind) r.behind = false;
        }
    *out = r;
    return true;
}

}  // namespace

void UpdateBandRoom() {
    Mat head;
    const bool seen = DevicePose(vr::k_unTrackedDeviceIndex_Hmd, &head);
    const double eye[3] = {head.m[0][3], head.m[1][3], head.m[2][3]};
    for (auto &[i, s] : g_screens) {
        s.bandRoom = {};
        Mat p;
        if (!seen || !s.visible || !ScreenPose(s, &p)) continue;
        std::vector<bandclear::Other> others;
        for (const auto &[j, o] : g_screens) {
            bandclear::Other r;
            if (j != i && o.visible && Footprint(s, p, o, eye, &r)) others.push_back(r);
        }
        s.bandRoom = bandclear::Room(s.metres, s.heightMetres(), others, kThinGrips * s.grip);
    }
}

bool LaserOnOther(const Screen &s, const Mat &p, const Mat &laser) {
    double u, v, own = 1e9;
    const bool onOwn = RayOnSurface(s, p, laser, &u, &v, &own) && std::fabs(u) <= s.metres / 2 && std::fabs(v) <= s.heightMetres() / 2;
    // (on this panel itself, only a panel in front of it has the laser; off it, one level with it too)
    const double reach = onOwn ? own : own + kBehind;
    for (const auto &[j, o] : g_screens) {
        Mat op;
        double ou, ov, dist;
        if (&o == &s || !o.visible || !ScreenPose(o, &op) || !RayOnSurface(o, op, laser, &ou, &ov, &dist)) continue;
        if (std::fabs(ou) <= o.metres / 2 && std::fabs(ov) <= o.heightMetres() / 2 && dist < reach) return true;
    }
    return false;
}

}  // namespace ftvr
