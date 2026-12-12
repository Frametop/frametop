// The camera surface needs an arm even when the tracker only supplies fingers.
// Keep this estimate out of tracking, gestures, cutouts and the avatar skeleton.
#pragma once

#include "handcamera.h"

namespace handcamera {

inline V3 Point(const float p[3]) { return {p[0], p[1], p[2]}; }

// End the visible piece before the lens. The returned copy's elbow is that
// endpoint, so the row selection, surface and fade all use the same length.
inline handcut::Hand WithArm(const handcut::Hand &h, const Mat &head, Params &look) {
    handcut::Hand out = h;
    const V3 eye = {head.m[0][3], head.m[1][3], head.m[2][3]};
    const V3 w = Point(h.p[0]), back = w - Point(h.p[9]);
    const double k = std::clamp(norm(back) / 0.0815, 0.7, 1.4);
    const double length = std::min(0.16 * k, norm(w - eye) - 0.15);
    if (!look.arm || length < 0.055) {
        out.hasElbow = false;
        return out;
    }
    V3 arm{};
    if (h.hasElbow && h.elbowConf >= 0.5f) arm = Point(h.elbow) - w;
    if (!(norm(arm) >= 0.15 && norm(arm) <= 0.42)) {
        // Quest has no elbow. Bend down and out from the shoulder-wrist
        // line. Use only heading for the shoulders, so looking down doesn't
        // lift the elbow. The hand axis alone fails when the wrist bends.
        const V3 right = unit({head.m[0][0], 0, head.m[2][0]});
        const V3 side = right * (h.right ? 1 : -1);
        const V3 shoulder = eye + side * 0.18 + V3{-right[2] * 0.07, -0.18, right[0] * 0.07};
        const V3 d = shoulder - w, axis = unit(d);
        const V3 low = side * 0.32 + V3{0, -1, 0};
        const double bend = std::sqrt(std::max(0., 0.28 * 0.28 - dot(d, d) * 0.25));
        arm = d * 0.5 + (low - axis * dot(low, axis)) * bend + unit(back) * 0.08;
        if (norm(arm) < 0.05) arm = low;
    }
    const V3 end = w + unit(arm) * length;
    for (int i = 0; i < 3; ++i) out.elbow[i] = float(end[i]);
    out.hasElbow = true;
    look.wrist[0] = float(length * 0.45);
    look.wrist[1] = float(length);
    return out;
}

}  // namespace handcamera
