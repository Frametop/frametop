// A grab between two panels resizes both (user, 2026-11-30: "If there are two displays whose grab edges
// would overlap, let's make it so that if you grab in between the displays, you can resize both at the same
// time"). Each panel's resize band stops at its half of the gap (bandclear.h), so a press in the gap lands
// on one of the two; where the other's band would reach as well, were the first panel not there, that one
// is resized along with it, by the edge that faces the first. Each edge keeps its distance from the laser,
// so the gap between the two stays as wide as it was, and each panel's far edge stays where it is: like
// the bar between two panes. Let go, both end (EndDragsBy: the same laser has them).
//   Edges only: a corner resizes its own panel. Not a panel whose size is locked, one that is glued to
// another, or one that is behind or in front of the first.
//   A setting (RESIZE_BOTH, Frametop Settings' Grab bars & corners; user, 2026-11-30: "a toggle setting ...
// to toggle the dual grab feature on and off. If off the collider up top should take priority, users might
// have to lock the front display to resize close displays"). Off, a press resizes the one panel whose band
// it is on. A panel whose size is locked has no band, and leaves the whole gap to the one beside it
// (bandclear.h's bandless), so locking the one in the way gives the other the gap.
#include "vrpanel.h"

#include <cmath>
#include <cstdio>

namespace ftvr {
namespace {

bool g_both = true;   // RESIZE_BOTH

// Away from the panel at that edge, in the room; and the way the edge runs.
void Outward(const Mat &p, int sx, int sy, double out[3]) {
    for (int i = 0; i < 3; ++i) out[i] = sx * p.m[i][0] + sy * p.m[i][1];
}
void Along(const Mat &p, int sx, double along[3]) {
    for (int i = 0; i < 3; ++i) along[i] = sx ? p.m[i][1] : p.m[i][0];
}

}  // namespace

void SetResizeBoth(bool on) {
    if (on != g_both) std::printf("resize: a grab between two panels resizes %s (RESIZE_BOTH)\n", on ? "both" : "the one it is on");
    g_both = on;
}

void StartResizeBoth(Screen &a, vr::TrackedDeviceIndex_t dev) {
    if (!g_both || a.resolutionLocked) return;   // a fixed-aspect drag scales only the chosen picture
    if (a.drag != Drag::Resize || a.dragDevice != dev || (a.cornerX != 0) == (a.cornerY != 0)) return;
    Mat l, pa;
    double ua, va, da;
    if (!LaserPose(dev, &l) || !ScreenPose(a, &pa) || !RayOnSurface(a, pa, l, &ua, &va, &da)) return;
    double outA[3], alongA[3];
    Outward(pa, a.cornerX, a.cornerY, outA);
    Along(pa, a.cornerX, alongA);
    Screen *other = nullptr;
    int ox = 0, oy = 0;
    double nearest = 1e9;
    for (auto &[j, b] : g_screens) {
        Mat pb;
        double ub, vb, db;
        if (&b == &a || !b.visible || b.drag != Drag::None || b.sizeLocked || b.resolutionLocked || b.glueTo >= 0 || b.layoutHeld || b.barPressMs >= 0) continue;
        if (!ScreenPose(b, &pb) || !RayOnSurface(b, pb, l, &ub, &vb, &db) || std::fabs(db - da) > bandclear::kLevel) continue;
        int bx, by;
        const double past = bandclear::PastEdge(b.metres, b.heightMetres(), ub, vb, &bx, &by);
        // (within the band it would have with nothing beside it: there the two bands would lie over each other)
        if (past < 0 || past > resizecorner::LegacyGlowSize(b.grip) || past >= nearest) continue;
        if (bx < 0 && HasGlued(j)) continue;   // (Steam's menu is on that side: UpdateCorner)
        double outB[3], alongB[3];
        Outward(pb, bx, by, outB);
        Along(pb, bx, alongB);
        const double ab[3] = {pb.m[0][3] - pa.m[0][3], pb.m[1][3] - pa.m[1][3], pb.m[2][3] - pa.m[2][3]};
        if (!bandclear::Facing(outA, alongA, outB, alongB, ab)) continue;   // (not the edge that faces a's)
        other = &b, ox = bx, oy = by, nearest = past;
    }
    if (!other) return;
    other->cornerX = ox, other->cornerY = oy;
    PlaceChrome(*other);
    StartDrag(*other, Drag::Resize, dev);
    if (other->drag == Drag::Resize)
        std::printf("screen %d: resized along with screen %d, grabbed between the two\n", ScreenIndexOf(*other) + 1, ScreenIndexOf(a) + 1);
}

}  // namespace ftvr
