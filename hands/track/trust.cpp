#include "trust.h"

#include "handgeom.h"
#include "handmodel.h"
#include "skeleton.h"

#include <algorithm>
#include <cmath>

namespace skel {

namespace {

// What can be in a landmark's way: the finger bones, the thumb's first, and the palm as its
// metacarpals and the line of knuckles.
struct Blocker {
    int a, b;
};
constexpr Blocker kBlockers[] = {{2, 3},  {3, 4},   {5, 6},   {6, 7},   {7, 8},   {9, 10},  {10, 11}, {11, 12},
                                 {13, 14}, {14, 15}, {15, 16}, {17, 18}, {18, 19}, {19, 20}, {1, 2},   {0, 1},
                                 {0, 5},  {0, 9},   {0, 13},  {0, 17},  {5, 9},   {9, 13},  {13, 17}};

constexpr int kFingerOf[21] = {-1, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4};

}   // namespace

uint32_t hidden_from(V3 cam, const V3 p[21], const double radius[21]) {
    uint32_t hidden = 0;
    for (int i = 0; i < 21; ++i) {
        const double L = norm(p[i] - cam);
        if (L < 1e-3) continue;
        for (const Blocker &b : kBlockers) {
            if (b.a == i || b.b == i) continue;
            const double r = std::min(radius[b.a], radius[b.b]);
            double s, t;
            // in the way: the sight line passes well inside the bone, clearly nearer the camera
            if (handgeom::seg_seg(cam, p[i], p[b.a], p[b.b], &s, &t) < 0.8 * r && s * L < L - 1.2 * r) {
                hidden |= 1u << i;
                break;
            }
        }
    }
    return hidden;
}

Trust judge(const Obs &o, const V3 expected[21], const double radius[21], double doubt_s[21], double dt, const Doubt &w) {
    Trust tr;
    // 1. hidden: from each camera, in the expected pose and as measured
    const int ncams = std::clamp(o.ncams, 0, kMaxCams);
    uint32_t any = 0, all = ncams ? ~0u : 0;
    for (int c = 0; c < ncams; ++c) {
        uint32_t h = hidden_from(o.cams[c], expected, radius);
        if (h) h &= hidden_from(o.cams[c], o.pts, radius);
        any |= h, all &= h;
    }
    tr.hidden = any, tr.hidden_all = all;

    // 2. each landmark's jump from where it was expected, the palm's own move taken out
    V3 palm{};
    for (int i : {0, 5, 9, 13, 17}) palm = palm + (o.pts[i] - expected[i]) * 0.2;
    V3 jump[21];
    double along[21], across[21], moved[5] = {};
    for (int i = 0; i < 21; ++i) {
        jump[i] = o.pts[i] - expected[i] - palm;
        const V3 ray = unit(o.pts[i] - o.eye);
        along[i] = dot(jump[i], ray), across[i] = norm(jump[i] - ray * along[i]);
        if (kFingerOf[i] >= 0 && i != kChainBase[kFingerOf[i]]) moved[kFingerOf[i]] += norm(jump[i]) / 3;
    }
    // collided: of two measured fingers inside each other, the one that jumped
    uint32_t collided = 0;
    for (int i = 0; i < 14 && w.collided > 0; ++i)
        for (int j = i + 1; j < 14; ++j) {
            const handgeom::Bone &a = handgeom::kBones[i], &b = handgeom::kBones[j];
            if (a.finger == b.finger) continue;
            const double d = handgeom::seg_seg(o.pts[a.a], o.pts[a.b], o.pts[b.a], o.pts[b.b]);
            if (handgeom::nearest_allowed(a, b, radius) - d < 0.003) continue;
            const int f = moved[a.finger] > moved[b.finger] ? a.finger : b.finger;
            if (moved[f] < 0.008) continue;
            for (int k = 1; k <= 3; ++k) collided |= 1u << (kChainBase[f] + k);
        }
    // depth: a step along the line of sight past what the step across would bring with it
    double excess[21];
    for (int i = 0; i < 21; ++i) {
        // the palm's landmarks move as one, and its step has been taken out: only a finger's own
        const bool finger = kFingerOf[i] >= 0 && i != kChainBase[kFingerOf[i]];
        excess[i] = w.depth > 0 && finger ? std::max(0.0, std::fabs(along[i]) - (0.008 + 2 * across[i])) : 0;
    }

    double jumped[21];   // how much each landmark is doubted for a jump, 0..1
    for (int i = 0; i < 21; ++i) {
        const bool hit = collided >> i & 1, deep = excess[i] > 0;
        doubt_s[i] = hit || deep ? doubt_s[i] + dt : 0;
        // a jump is doubted in full at first, then less: by kDoubtS it has stayed, and stands
        const double fresh = hit || deep ? std::clamp(1 - (doubt_s[i] - dt) / kDoubtS, 0.0, 1.0) : 0;
        const double kc = hit ? fresh * w.collided : 0, kd = deep ? fresh * w.depth : 0;
        jumped[i] = std::max(kc, kd);
        if (jumped[i] > 0) tr.doubted |= 1u << i;
        double gl = 0.012 * kc, gd = std::hypot(0.03 * kc, excess[i] * kd);
        if (all >> i & 1) gl = std::hypot(gl, 0.012 * w.hidden), gd = std::hypot(gd, 0.04 * w.hidden);
        else if (any >> i & 1) gl = std::hypot(gl, 0.006 * w.hidden), gd = std::hypot(gd, 0.025 * w.hidden);
        tr.grow_l[i] = gl, tr.grow_d[i] = gd;
    }
    // a chain moves the filter by how much of it can be believed
    for (int c = 0; c < 5; ++c) {
        double lost = 0;
        for (int k = 1; k <= 3; ++k) {
            const int i = kChainBase[c] + k;
            lost += std::max({(all >> i & 1) ? w.hidden : 0.0, (any >> i & 1) ? 0.5 * w.hidden : 0.0, jumped[i]}) / 3;
        }
        tr.chain[c] = 1 - 0.85 * std::min(lost, 1.0);
    }
    return tr;
}

}   // namespace skel
