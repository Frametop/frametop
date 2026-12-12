// Align the colour exposure with the tracking exposure, without moving the
// hand, changing either eye's projection, or waiting for another frame.
#pragma once

#include "handcamera.h"

namespace handcamera {

struct LumaPlane {
    const Cam &camera;
    const std::vector<uint8_t> &pixels;
    int first, last;

    bool valid() const {
        return first >= 0 && last <= camera.cal.height && first < last && camera.cal.width > 0 &&
               pixels.size() >= size_t(last - first) * camera.cal.width;
    }
    // An invalid sample must not introduce an edge at a crop boundary.
    int at(V2 p) const {
        int w = camera.cal.width;
        if (!(p[0] >= 0 && p[0] < w - 1 && p[1] >= first && p[1] < last - 1)) return -1;
        return pixels[size_t(int(p[1] + .5) - first) * w + int(p[0] + .5)];
    }
};

// At finger depth, find the small translation of the colour picture which
// best matches edges in IR. Work in the colour sensor's pixels: the lenses
// have different resolutions, poses and distortion. Bright and dark
// backgrounds can reverse the direction of the brightness change.
constexpr int kSearchSteps = 6;
inline int SearchStep(double scale) {
    return int(std::clamp(.0018 * scale + .5, 1., 6.));
}

inline V2 RegisterColour(const LumaPlane &rgb, const LumaPlane &ir, const Mat &head, const handcut::Hand &h) {
    if (!ir.valid() || !rgb.valid()) return {};
    const double scale = See(rgb.camera, head, h.p[9]).perM;
    if (!(scale > 0)) return {};
    const int step = SearchStep(scale), reach = kSearchSteps * step;
    const int w = rgb.camera.cal.width;
    struct Edge { int a, b, contrast; };
    Edge edges[20 * 2 * 11];
    int count = 0;
    double energy = 0;
    for (int j = 1; j < 21; ++j) {
        const Spot s = See(ir.camera, head, h.p[j]);
        if (!Usable(ir.camera, s)) continue;
        const V3 joint = RoomToHead(head, h.p[j]);
        double depth;
        rgb.camera.cal.project(joint, &depth);
        if (depth <= .04) continue;
        const double distance = norm(joint - ir.camera.cal.origin);
        auto project = [&](V2 uv) {
            const V3 point = ir.camera.cal.origin + ir.camera.cal.ray(uv) * distance;
            return rgb.camera.cal.project(point, nullptr);
        };
        const V2 centre{s.x, s.y};
        // A local linear mapping between the two lens images for each
        // cross-section. Compare 3 mm steps through each joint, including
        // flat areas so a nearby unrelated edge can't win by itself.
        for (V2 dir : {V2{1, 0}, V2{0, 1}}) {
            const V2 delta = dir * (.003 * s.perM);
            const V2 start = project(centre - delta * 5.5);
            const V2 dx = (project(centre + delta * 5.5) - start) * (1. / 11);
            int prev = -1, idx = -1;
            for (int i = 0; i <= 11; ++i) {
                const V2 p = start + dx * i;
                const int val = ir.at(centre + delta * (i - 5.5));
                if (val < 0 || !(p[0] >= reach && p[0] < w - reach - 1 &&
                                 p[1] >= rgb.first + reach && p[1] < rgb.last - reach - 1)) {
                    prev = -1;
                    continue;
                }
                const int at = (int(p[1] + .5) - rgb.first) * w + int(p[0] + .5);
                if (prev >= 0) {
                    const int contrast = std::min(std::abs(val - prev), 48);
                    edges[count++] = {idx, at, contrast};
                    energy += contrast * contrast;
                }
                idx = at, prev = val;
            }
        }
    }
    if (count < 120 || energy < 49 * count) return {};
    auto score = [&](int x, int y) {
        int dot = 0, mag = 0;
        const int d = y * w + x;
        for (int i = 0; i < count; ++i) {
            const Edge &e = edges[i];
            const int contrast = std::min(std::abs(rgb.pixels[e.a + d] - rgb.pixels[e.b + d]), 48);
            dot += e.contrast * contrast;
            mag += contrast * contrast;
        }
        const double r = (x * x + y * y) / double(reach * reach);
        return dot / std::sqrt(energy * std::max(1, mag)) - .06 * r;
    };
    double base = score(0, 0), best = base;
    int bx = 0, by = 0;
    for (int y = -reach; y <= reach; y += step)
        for (int x = -reach; x <= reach; x += step) {
            const double s = score(x, y);
            if (s > best) best = s, bx = x, by = y;
        }
    // The coarse grid is several pixels apart for a nearby hand. Refine
    // the winning cell before weighting its score, including the central
    // cell so a small offset needn't jump straight from zero to one step.
    for (int stride = (step + 1) / 2; step > 1 && stride; stride /= 2) {
        const int cx = bx, cy = by;
        for (int y = cy - stride; y <= cy + stride; y += stride)
            for (int x = cx - stride; x <= cx + stride; x += stride) {
                if ((x == cx && y == cy) || std::abs(x) > reach || std::abs(y) > reach) continue;
                const double s = score(x, y);
                if (s > best) best = s, bx = x, by = y;
            }
    }
    if (best < .60 || best <= base) return {};
    // Subpixel peak. Weak evidence pulls the correction back to zero.
    auto refine = [&](int x, int y) {
        if (std::abs(bx * x + by * y) == reach) return 0.;
        const double lo = score(bx - x, by - y), hi = score(bx + x, by + y);
        // A winner on the last search cell's edge may still be on a
        // slope. A parabola there can extrapolate far beyond the crop.
        if (lo > best || hi > best) return 0.;
        return .5 * (hi - lo) / std::max(.001, 2 * best - lo - hi);
    };
    const double strength = std::clamp((best - base - .02) / .11, 0., 1.) * std::clamp((best - .60) / .10, 0., 1.);
    return V2{bx + refine(1, 0), by + refine(0, 1)} * strength;
}

// Only damp the residual sensor offset. The hand pose, glide and source
// exposures are still current. Measure speed relative to the headset so
// a head turn also releases the filter.
struct ColourAlignmentHistory {
    V2 shift{};
    V3 palm{};
    int rgb = -1, ir = -1;
    int64_t time = 0, exposure = 0;
    double motion = 0;

    V2 Update(V2 measured, int colourLens, int trackingLens, const Mat &head,
              const handcut::Hand &h, int64_t captureNs, const Cam &lens, int64_t colourNs) {
        V3 here{};
        for (int j : {0, 5, 9, 17}) here = here + RoomToHead(head, h.p[j]) * .25;
        const double dt = (captureNs - time) * 1e-9;
        double moving = 0;
        if (time && rgb == colourLens && ir == trackingLens && dt >= 0 && dt < .12) {
            if (dt == 0) return shift;
            const double speed = norm(here - palm) / dt;
            moving = std::clamp((speed - .055) / .20, 0., 1.);
            // Release on the first frame of motion and the first frame
            // after it stops. A moving exposure's offset can be much larger.
            const double keep = std::exp(-dt / .085) * (1 - std::max(motion, moving));
            measured = measured + (shift - measured) * keep;
            // Two tracking frames can share one colour picture. The palm
            // then occupies exactly the same sensor pixels it did last
            // time. Carry that lookup along the measured palm displacement
            // even when the IR and colour edges give a weak match.
            if (colourNs && exposure == colourNs && moving > 0 && dt < .04) {
                double z0, z1;
                const V2 before = lens.cal.project(palm, &z0), now = lens.cal.project(here, &z1);
                const V2 locked = shift + (before - now);
                const int reach = kSearchSteps * SearchStep(See(lens, head, h.p[9]).perM);
                if (z0 > .04 && z1 > .04 && std::abs(locked[0]) <= reach && std::abs(locked[1]) <= reach)
                    measured = measured + (locked - measured) * moving;
            }
        }
        shift = measured;
        palm = here;
        motion = moving;
        time = captureNs;
        exposure = colourNs;
        rgb = colourLens;
        ir = trackingLens;
        return shift;
    }
};

}  // namespace handcamera
