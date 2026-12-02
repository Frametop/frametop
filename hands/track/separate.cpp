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
constexpr int kPairs = 6;       // pairs of the four fingers
constexpr double kLetGo = 0.3;     // s: a held turn falls to 1/e in this long once the fingers stay apart without it
constexpr double kNone = 1e-3;     // rad: a held turn under this is none

double gap(const handgeom::Contact &c, const V3 pts[21]) {
    const handgeom::Bone &a = handgeom::kBones[c.i], &b = handgeom::kBones[c.j];
    return handgeom::seg_seg(pts[a.a], pts[a.b], pts[b.a], pts[b.b]);
}

// Whether the two bones of a contact lie past each other: either's ends on the far side of the
// other's, along the line from the second finger's knuckle to the first's (kBones and fingers run
// thumb to little, so the first is the one nearer the thumb).
bool across(const handgeom::Contact &c, const int fingers[2], const V3 pts[21]) {
    const handgeom::Bone &a = handgeom::kBones[c.i], &b = handgeom::kBones[c.j];
    const V3 thumbward = pts[4 * fingers[0] + 1] - pts[4 * fingers[1] + 1];
    return dot(pts[a.a] - pts[b.a], thumbward) < 0 || dot(pts[a.b] - pts[b.b], thumbward) < 0;
}

}   // namespace

int separate(const Shape &s, int side, const Rot &R, V3 t, const double qf[kParams], Apart &held, double dt,
             const double radius[21], double limits, double q[kParams]) {
    int spread = 0;
    V3 pts[21];
    Rot frames[21];
    if (dt <= 0) held = {};
    // q: qf with each finger's held turn, eased by `ease` but for the fingers in `whole`
    bool whole[5] = {};
    auto turned = [&](double ease) {
        std::copy(qf, qf + kParams, q);
        for (int c = 1; c < 5; ++c) {
            int n;
            const Dof *dofs = chain_dofs(c, &n);
            q[kChainQ[c]] = std::clamp(qf[kChainQ[c]] + held.turn[c] * (whole[c] ? 1 : ease), dofs[0].lo * limits, dofs[0].hi * limits);
        }
    };
    // Each held turn eases off, but for the fingers that lie inside another with less: those keep
    // theirs whole. Finger by finger, so two fingers that stay crossed don't hold a third's, and
    // pair by pair, deepest first: a pair still inside each other with its turn whole (the pass
    // below turns it further) doesn't stop the look at the others.
    const double ease = std::exp(-dt / kLetGo);
    const bool any = std::any_of(held.turn, held.turn + 5, [](double v) { return v != 0; });
    turned(ease);
    bool seen[5][5] = {};
    for (int tries = 0; any && tries < kPairs; ++tries) {
        Skeleton::pose(s, side, R, t, q, pts, frames);
        const handgeom::Contact c = handgeom::deepest_contact(pts, radius, false, seen);
        if (c.depth < kDeep) break;
        const int a = handgeom::kBones[c.i].finger, b = handgeom::kBones[c.j].finger;
        seen[a][b] = true;
        if (whole[a] && whole[b]) continue;
        whole[a] = whole[b] = true;
        turned(ease);
    }
    // One go at parting them, from q: the passes it took, and how deep the deepest pair is left.
    // known: two bones that lie past each other turn the way fingers part, whatever a small turn
    // gains.
    auto part = [&](bool known, int &passes) {
        for (passes = 0;; ++passes) {
            Skeleton::pose(s, side, R, t, q, pts, frames);
            const handgeom::Contact c = handgeom::deepest_contact(pts, radius, false);   // thumb pairs are left alone
            if (c.depth < kDeep || passes == kPasses) return c.depth;
            // how much each of the two knuckles' spread opens the gap, by trying it
            const int fingers[2] = {handgeom::kBones[c.i].finger, handgeom::kBones[c.j].finger};   // kBones runs thumb to little
            const double d0 = gap(c, pts);
            const bool cross = known && across(c, fingers, pts);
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
                const double turn = cross || sq <= kFlat * kFlat ? (k ? -kCrossed : kCrossed) : std::clamp(c.depth * rate[k] / sq, -kMaxTurn, kMaxTurn);
                int n;
                const Dof *dofs = chain_dofs(fingers[k], &n);
                double &a = q[kChainQ[fingers[k]]];
                a = std::clamp(a + turn, dofs[0].lo * limits, dofs[0].hi * limits);
            }
        }
    };
    // Following what a small turn gains parts most pairs. It fails for fingers that cross at
    // different bends: their bones pass each other, the gap opens by turning further across, and
    // both end at their limits still inside each other. So when it leaves a pair inside each other,
    // the known way gets a go from the same start, and the one that leaves less is kept. (The
    // known way alone does worse: on a recording it left twice as many frames inside each other.)
    double from[kParams], first[kParams];
    std::copy(q, q + kParams, from);
    const double left = part(false, spread);
    if (left >= kDeep) {
        int passes;
        std::copy(q, q + kParams, first), std::copy(from, from + kParams, q);
        if (part(true, passes) < left - kDeep) spread = passes;
        else std::copy(first, first + kParams, q);
    }
    for (int c = 1; c < 5; ++c) {
        held.turn[c] = q[kChainQ[c]] - qf[kChainQ[c]];
        if (std::fabs(held.turn[c]) < kNone) held.turn[c] = 0;
    }
    return spread;
}

}   // namespace skel
