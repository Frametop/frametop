// The camera surface needs an arm even when the tracker only supplies fingers.
// Keep this estimate out of tracking, gestures, cutouts and the avatar skeleton.
#pragma once

#include "handregistration.h"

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

// Measure the visible width perpendicular to the projected arm. Twisting
// the palm changes the axes of the wrist, but should not flatten the arm
// to the palm's thickness. Both eyes share one surface for this exposure.
inline handcut::Hull ArmHull(const handcut::Hand &h, const Mat &head, const LumaPlane &ir, float *brightness = nullptr) {
    handcut::Hull hull;
    if (brightness) *brightness = 0;
    if (!h.hasElbow || !ir.valid()) return hull;
    const V3 wrist = Point(h.p[0]), arm = Point(h.elbow) - wrist;
    const V3 eye{head.m[0][3], head.m[1][3], head.m[2][3]};
    auto cross = [](V3 a, V3 b) {
        return V3{a[1]*b[2] - a[2]*b[1], a[2]*b[0] - a[0]*b[2], a[0]*b[1] - a[1]*b[0]};
    };
    const V3 across = cross(unit(arm), unit(wrist - eye));
    if (norm(across) < .25) return hull;   // end-on: keep the original tube
    const V3 side = unit(across), deep = unit(cross(arm, side));
    const double k = std::clamp(norm(Point(h.p[9]) - wrist) / .0815, .7, 1.4);
    double offsets[7], radii[7], lights[7];
    int count = 0;
    for (int i = 0; i < 7; ++i) {
        const double t = .25 + .08 * i;
        auto sample = [&](double x) {
            const V3 p = wrist + arm * t + side * x;
            const float pos[3] = {float(p[0]), float(p[1]), float(p[2])};
            const Spot s = See(ir.camera, head, pos);
            return Usable(ir.camera, s) ? ir.at({s.x, s.y}) : -1;
        };
        const int centre = sample(0), left = sample(-.006 * k), right = sample(.006 * k);
        if (std::min({centre, left, right}) < 0) continue;
        const double light = (centre + left + right) / 3.;
        if (light < 32) continue;
        // Require dark room on both sides. A crop boundary, a shadow
        // one sample wide, or a bright desk cannot set the arm width.
        auto edge = [&](int sign) {
            int dark = 0;
            for (int j = 5; j <= 32; ++j) {
                const int l = sample(sign * j * .002 * k);
                if (l < 0) break;
                dark = l < .55 * light ? dark + 1 : 0;
                if (dark == 2) return (j - 1.5) * .002 * k;
            }
            return 0.;
        };
        const double a = edge(-1), b = edge(1);
        if (!a || !b || a + b < .040 * k || a + b > .094 * k) continue;
        // Estimate the far ring and centre drift from each section.
        lights[count] = light;
        offsets[count] = (b - a) * .5 / t;
        radii[count++] = (a + b) * .5 + (1 - t) * .010 * k;
    }
    double shift = 0, end = .036 * k;
    if (count >= 3) {
        std::nth_element(offsets, offsets + count / 2, offsets + count);
        std::nth_element(radii, radii + count / 2, radii + count);
        std::nth_element(lights, lights + count / 2, lights + count);
        if (brightness) *brightness = float(lights[count / 2] / 255.);
        shift = std::clamp(offsets[count / 2], -.020 * k, .020 * k);
        end = std::clamp(radii[count / 2], .030 * k, .048 * k);
    }
    for (int ring : {0, 1}) {
        const V3 c = ring ? wrist + arm + side * shift : wrist;
        const double radius = ring ? end : std::clamp(end - .010 * k, .024 * k, .032 * k);
        for (int i = 0; i < 8; ++i) {
            const double angle = i * M_PI / 4;
            const V3 p = c + side * (radius * std::cos(angle)) + deep * ((ring ? .029 : .020) * k * std::sin(angle));
            hull.v.push_back({float(p[0]), float(p[1]), float(p[2])});
        }
    }
    return hull;
}

}  // namespace handcamera
