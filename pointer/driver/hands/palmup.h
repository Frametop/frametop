// The palm turned toward the eyes, open, as Frametop's palm menu sees it (screens/palmmenu.cpp
// PalmUp, with its Params' thresholds). In a VR game, index to thumb then is the Steam button (user,
// 2026-12-07: "if you do a palm facing the user and then tap index and thumb, that it opens the Steam
// menu"). Plain math on the head-frame joints (the head at the origin, looking down -Z), no OpenVR.
#pragma once

#include "skeleton.h"

#include <algorithm>
#include <cmath>

namespace fthand {

struct PalmUpParams {
    double facing = 55, facingLeave = 70;   // the palm's normal within this of the line to the head (deg)
    double look = 55, lookLeave = 65;       // the palm within this of where the head looks (deg)
    double open = 1.35, openLeave = 1.15;   // middle, ring and little: tip-to-wrist over knuckle-to-wrist
    double nearest = 0.15, farthest = 0.70; // the palm this far from the head (m)
};

// was: it was up last frame (the leave thresholds apply).
inline bool PalmUp(const HandJoints &h, bool was, const PalmUpParams &k = {}) {
    const Vec3 w = h.joint[0].p;
    Vec3 n = md::Cross(h.joint[5].p - w, h.joint[17].p - w);   // handshape.h's PalmNormal
    const double nl = md::Length(n);
    if (nl < 1e-9) return false;
    n = n * ((h.right ? 1.0 : -1.0) / nl);
    const Vec3 palm = (w + h.joint[9].p) * 0.5;
    const double dist = md::Length(palm);
    if (dist < k.nearest || dist > k.farthest) return false;
    const Vec3 to = palm * (-1.0 / dist);
    const auto deg = [](double c) { return std::acos(std::clamp(c, -1.0, 1.0)) * 180 / M_PI; };
    double open = 0;
    for (int f = 1; f < 4; ++f) {
        const int k0 = 5 + 4 * f;
        const double knuckle = md::Length(h.joint[k0].p - w);
        open += (knuckle > 1e-4 ? md::Length(h.joint[k0 + 3].p - w) / knuckle : 2) / 3;
    }
    return deg(md::Dot(n, to)) <= (was ? k.facingLeave : k.facing) && deg(to.z) <= (was ? k.lookLeave : k.look) &&
           open >= (was ? k.openLeave : k.open);
}

}  // namespace fthand
