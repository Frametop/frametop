// Align the colour exposure with the tracking exposure, without moving the
// hand, changing either eye's projection, or waiting for another frame.
#pragma once

#include "handcamera.h"
#include "handglide.h"
#include "handlensfit.h"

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

struct ColourMatch {
    V2 offset{};
    double strength = 0;
};

inline ColourMatch RegisterColour(const LumaPlane &rgb, const LumaPlane &ir, const Mat &head, const handcut::Hand &h) {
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
    if (best < .60) return {};
    const double quality = std::clamp((best - .60) / .10, 0., 1.);
    // A good match at the original projection is evidence for zero.
    // A flat or unrelated picture gives no measurement at all.
    if (!bx && !by) return {{}, quality};
    // Subpixel peak.
    auto refine = [&](int x, int y) {
        if (std::abs(bx * x + by * y) == reach) return 0.;
        const double lo = score(bx - x, by - y), hi = score(bx + x, by + y);
        // A winner on the last search cell's edge may still be on a
        // slope. A parabola there can extrapolate far beyond the crop.
        if (lo > best || hi > best) return 0.;
        return .5 * (hi - lo) / std::max(.001, 2 * best - lo - hi);
    };
    const double improvement = std::clamp((best - base - .02) / .11, 0., 1.);
    return {{bx + refine(1, 0), by + refine(0, 1)}, quality * improvement};
}

// Keep the slowly changing lens offset separate from the motion between
// exposures. Only the offset is filtered. The hand pose and glide are live.
// `home` is what the lens pair is known to need (handlensfit.h): a hand that comes to a lens
// starts from it rather than from one match, and fades back to it, not to zero, once matches
// stop. Without it (confidence 0) a new pairing starts from its first match, as before.
struct ColourAlignmentHistory {
    V2 shift{}, bias{}, home{};
    V3 palm{}, velocity{};
    handglide::Travel travel;   // relative to the camera, including head turns
    bool velocityKnown = false;   // velocity is measured: two frames of this pair (a lens change starts it at zero)
    int rgb = -1, ir = -1;
    int64_t time = 0, exposure = 0, lastGood = 0;

    V2 Update(ColourMatch match, const Use &colour, int trackingLens, const Mat &head,
              const handcut::Hand &h, int64_t captureNs, const Cam &lens, double lagMs,
              lensfit::Prior prior = {}) {
        V3 here{};
        for (int j : {0, 5, 9, 17}) here = here + RoomToHead(head, h.p[j]) * .25;
        const double dt = (captureNs - time) * 1e-9;
        const bool same = time && rgb == colour.camera && ir == trackingLens && dt >= 0 && dt < .12;
        if (same && dt == 0) return shift;
        velocityKnown = same;
        const int reach = kSearchSteps * SearchStep(See(lens, head, h.p[9]).perM);
        home = prior.confidence > 0 ? prior.offset : V2{};
        if (!same) {
            travel = {};
            velocity = {};
            // One match is a single frame's word; a known lens's own offset outweighs it.
            const double trust = prior.confidence > 0 ? match.strength * (1 - .7 * prior.confidence) : match.strength;
            bias = shift = home + (match.offset - home) * trust;
            lastGood = captureNs;
        } else {
            // Head-relative velocity also accounts for turning the headset.
            // Dequeue times include scheduling noise. Bound the extrapolation
            // and do not integrate it into the lens offset across frames.
            const V3 observed = (here - palm) * (1 / dt);
            const double speed = norm(observed);
            const double keep = std::exp(-dt / .016);
            velocity = speed < 4 ? observed + (velocity - observed) * keep : V3{};
            velocityKnown = speed < 4;   // (a tracking jump: its zero isn't a measured one)
            if (!velocityKnown) travel = {};
            const double weight = velocityKnown ? travel.Update(observed.data(), dt) : 0;
            const double moving = weight * std::clamp((norm(velocity) - .03) / .05, 0., 1.);
            const double skew = std::clamp(colour.dequeueDeltaNs * 1e-9 - lagMs * .001, -.025, .025);
            double z0, z1;
            const V2 now = lens.cal.project(here, &z0);
            const V2 then = lens.cal.project(here + velocity * skew, &z1);
            V2 motion{};
            if (z0 > .04 && z1 > .04) motion = (then - now) * moving;
            // With exactly the same exposure the old lookup is known.
            // Avoid predicting it from timing or training on it twice.
            const bool repeat = exposure && exposure == colour.dequeuedNs && dt < .04;
            if (repeat) {
                const V2 before = lens.cal.project(palm, &z1);
                if (z0 > .04 && z1 > .04 && speed < 4)
                    motion = (shift - bias) + (before - now) * (weight * std::clamp((speed - .03) / .05, 0., 1.));
            } else if (match.strength > 0) {
                const V2 error = match.offset - (bias + motion);
                const double gain = (1 - std::exp(-dt / .15)) * match.strength;
                // Limit the effect of a false peak on a neighbouring finger.
                bias = bias + error * std::min(gain, .8 / std::max(.001, norm(error)));
                if (match.strength >= .2) lastGood = captureNs;
            }
            if (captureNs - lastGood > 500'000'000) bias = home + (bias - home) * std::exp(-dt / .2);
            shift = bias + motion;
            for (double &v : shift) v = std::clamp(v, -double(reach), double(reach));
        }
        palm = here;
        time = captureNs;
        exposure = colour.dequeuedNs;
        rgb = colour.camera;
        ir = trackingLens;
        return shift;
    }
};

}  // namespace handcamera
