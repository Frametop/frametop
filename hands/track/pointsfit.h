// A skeleton record straight from 21 points, for hands Meta's model leads (tracker.cpp): its points are
// its own skeleton already, so nothing is fitted to them (the fit shrank the hand and bent the thumb),
// but readers that build on the skeleton (the SteamVR hand controllers, pointer/driver/hands) still
// need one: the points, each joint's frame from its bone and the back of the hand, and the bone lengths.
#pragma once

#include "handmodel.h"
#include "skeleton.h"

namespace pointsfit {

// The bone that starts at joint i (MediaPipe's 21): toward its child, or a tip's own bone.
inline V3 bone_at(const V3 p[21], int i) {
    if (i == 0) return p[9] - p[0];                              // the wrist: toward the middle knuckle
    const bool tip = i % 4 == 0;
    return tip ? p[i] - p[i - 1] : p[i + 1] - p[i];
}

// side: +1 right, -1 left. Frames as skeleton.h: -Z along the bone, +Y out of the back of the hand.
inline void fill(const V3 p[21], int side, int64_t ns, skel::Fit &f) {
    // The back of the hand: right hand palm down, fingers ahead, index knuckle to the left: +Y.
    const V3 back = unit(skel::cross(p[17] - p[5], p[9] - p[0]) * double(side));
    for (int i = 0; i < 21; ++i) {
        const V3 z = unit(bone_at(p, i) * -1.0);
        const V3 y = unit(back - z * dot(back, z));
        const V3 x = skel::cross(y, z);
        for (int r = 0; r < 3; ++r) f.frames[i].m[r][0] = x[r], f.frames[i].m[r][1] = y[r], f.frames[i].m[r][2] = z[r];
        f.pts[i] = f.raw[i] = p[i];
        f.radius[i] = i == 0 ? 0.02 : 0.008;
    }
    for (int b = 0; b < 20; ++b) {
        const int child = b + 1, parent = child % 4 == 1 ? 0 : child - 1;
        f.len[b] = norm(p[child] - p[parent]);
    }
    f.R = f.Rf = f.frames[0];
    f.t = p[0];
    f.cf = (p[0] + p[9]) * 0.5;
    f.side = side;
    f.ns = ns;
    f.rms = 0;
    f.valid = true;
}

}  // namespace pointsfit
