#include "separate.h"

#include "handgeom.h"
#include "handmodel.h"

#include <algorithm>
#include <cmath>

namespace skel {

namespace {

constexpr double kDeep = 0.001;    // m inside each other before a pair is spread
constexpr double kStep = 0.01;     // rad: the probe for how a knuckle's spread moves the bones apart
constexpr double kMaxTurn = 0.2;   // rad a knuckle is spread by in one pass, at most
constexpr double kFlat = 0.01;     // m/rad: under this a small turn parts nothing, as for fingers that cross
constexpr double kCrossed = 0.1;   // rad a pass turns each of two fingers that cross
constexpr int kPasses = 5;

double gap(const handgeom::Contact &c, const V3 pts[21]) {
    const handgeom::Bone &a = handgeom::kBones[c.i], &b = handgeom::kBones[c.j];
    return handgeom::seg_seg(pts[a.a], pts[a.b], pts[b.a], pts[b.b]);
}

}   // namespace

int separate(const Shape &s, int side, const Rot &R, V3 t, double q[kParams], const double radius[21], double limits) {
    int spread = 0;
    V3 pts[21];
    Rot frames[21];
    for (int pass = 0; pass < kPasses; ++pass) {
        Skeleton::pose(s, side, R, t, q, pts, frames);
        const handgeom::Contact c = handgeom::deepest_contact(pts, radius, false);   // thumb pairs are left alone
        if (c.depth < kDeep) break;
        // how much each of the two knuckles' spread opens the gap, by trying it
        const int fingers[2] = {handgeom::kBones[c.i].finger, handgeom::kBones[c.j].finger};   // kBones runs thumb to little
        const double d0 = gap(c, pts);
        double rate[2], sq = 0;
        for (int k = 0; k < 2; ++k) {
            double &a = q[kChainQ[fingers[k]]];   // a finger's first angle: the knuckle's spread
            const double keep = a;
            a = keep + kStep;
            Skeleton::pose(s, side, R, t, q, pts, frames);
            rate[k] = (gap(c, pts) - d0) / kStep;
            a = keep;
            sq += rate[k] * rate[k];
        }
        for (int k = 0; k < 2; ++k) {
            // Fingers that cross gain nothing from a small turn: the one nearer the thumb turns
            // toward the thumb's side (a spread angle's positive way) and the other away from it.
            const double turn = sq > kFlat * kFlat ? std::clamp(c.depth * rate[k] / sq, -kMaxTurn, kMaxTurn) : k ? -kCrossed : kCrossed;
            int n;
            const Dof *dofs = chain_dofs(fingers[k], &n);
            double &a = q[kChainQ[fingers[k]]];
            a = std::clamp(a + turn, dofs[0].lo * limits, dofs[0].hi * limits);
        }
        ++spread;
    }
    return spread;
}

}   // namespace skel
