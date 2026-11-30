#include "../bandclear.h"
#include "../resizecorner.h"
#include <cassert>
#include <cmath>
#include <iostream>

namespace {
bool Near(double a, double b) { return std::fabs(a - b) < 1e-9; }
bool In(const bandclear::Other &o, double u, double v) { return u > o.u0 && u < o.u1 && v > o.v0 && v < o.v1; }
}  // namespace

int main() {
    using bandclear::kFree;
    const double W = 1.2, H = 0.7, thin = 0.015;
    // nothing near: free all round
    auto r = bandclear::Room(W, H, {}, thin);
    for (int sx : {-1, 0, 1})
        for (int sy : {-1, 0, 1})
            if (sx || sy) assert(r.At(sx, sy) == kFree);

    // one beside the right edge, 6 cm off: half the gap there and at that edge's corners, the rest free
    r = bandclear::Room(W, H, {{W / 2 + 0.06, W / 2 + 1.0, -H / 2, H / 2, false}}, thin);
    assert(Near(r.Edge(1, 0), 0.03) && r.Edge(-1, 0) == kFree && r.Edge(0, 1) == kFree && r.Edge(0, -1) == kFree);
    assert(Near(r.Corner(1, 1), 0.03) && Near(r.Corner(1, -1), 0.03) && r.Corner(-1, 1) == kFree && r.Corner(-1, -1) == kFree);

    // touching, or lying across the edge: no room there
    for (double start : {W / 2, W / 2 - 0.2}) {
        r = bandclear::Room(W, H, {{start, W / 2 + 1.0, -0.1, 0.1, false}}, thin);
        assert(r.Edge(1, 0) == 0 && r.Corner(1, 1) == 0 && r.Edge(0, 1) == kFree && r.Edge(-1, 0) == kFree);
    }

    // one above and wider, overhanging both sides: the top's room alone (it isn't beside the left or right edge)
    r = bandclear::Room(W, H, {{-W, W, H / 2 + 0.04, H / 2 + 0.5, false}}, thin);
    assert(Near(r.Edge(0, 1), 0.02) && r.Edge(1, 0) == kFree && r.Edge(-1, 0) == kFree && r.Edge(0, -1) == kFree);
    assert(Near(r.Corner(1, 1), 0.02) && Near(r.Corner(-1, 1), 0.02) && r.Corner(1, -1) == kFree);

    // one off the top right corner only: that corner's room, by the larger of its gaps, and no edge's
    r = bandclear::Room(W, H, {{W / 2 + 0.02, W / 2 + 1.0, H / 2 + 0.10, H / 2 + 0.6, false}}, thin);
    assert(Near(r.Corner(1, 1), 0.05) && r.Edge(1, 0) == kFree && r.Edge(0, 1) == kFree && r.Corner(1, -1) == kFree);

    // inside this panel (a window in front of a screen, from the screen's side): nothing is past an edge
    r = bandclear::Room(W, H, {{-0.2, 0.2, -0.1, 0.1, false}}, thin);
    assert(r.Deepest() == kFree && r.Edge(1, 0) == kFree && r.Corner(-1, -1) == kFree);

    // a panel behind, all round this one (a screen, from the window in front of it): a thin band stays
    r = bandclear::Room(W, H, {{-2, 2, -2, 2, true}}, thin);
    for (int sx : {-1, 0, 1})
        for (int sy : {-1, 0, 1})
            if (sx || sy) assert(Near(r.At(sx, sy), thin));
    // ...and one behind with a gap wider than that: half the gap, as any other
    r = bandclear::Room(W, H, {{W / 2 + 0.10, W / 2 + 1.0, -H / 2, H / 2, true}}, thin);
    assert(Near(r.Edge(1, 0), 0.05));

    // Capped: the band's own depth where there is room, the room where there is less
    r = bandclear::Room(W, H, {{W / 2 + 0.06, W / 2 + 1.0, -H / 2, H / 2, false}}, thin);
    const auto d = bandclear::Capped(r, 0.10, 0.13);
    assert(Near(d.Edge(1, 0), 0.03) && Near(d.Edge(-1, 0), 0.10) && Near(d.Corner(1, 1), 0.03) && Near(d.Corner(-1, 1), 0.13));
    assert(Near(d.Deepest(), 0.13));

    // The rule itself: with those depths, no point on another panel is a hit, in any layout of neighbours
    // beside it, above it and off its corners; and in a gap, a point is at most one panel's.
    const double out = 0.108, cornerOut = resizecorner::CornerOut(out), arm = resizecorner::GlowArm(W, H);
    for (double gap : {0.0, 0.005, 0.04, 0.12, 0.5}) {
        for (double shift : {-0.5, 0.0, 0.31}) {
            const std::vector<bandclear::Other> others = {
                {W / 2 + gap, W / 2 + gap + 0.9, -H / 2 + shift, H / 2 + shift, false},          // beside the right edge
                {-W / 2 + shift, W / 2 + shift, H / 2 + gap, H / 2 + gap + 0.6, false},          // above
                {-W / 2 - gap - 0.8, -W / 2 - gap, -H / 2 - gap - 0.5, -H / 2 - gap, false},     // off the bottom left corner
            };
            const auto depths = bandclear::Capped(bandclear::Room(W, H, others, thin), out, cornerOut);
            int hits = 0;
            for (double x = -W / 2 - 0.3; x <= W / 2 + 0.3; x += 0.0037)
                for (double y = -H / 2 - 0.3; y <= H / 2 + 0.3; y += 0.0041) {
                    int sx = 0, sy = 0;
                    if (!resizecorner::GlowHit(W, H, arm, depths, x, y, &sx, &sy)) continue;
                    ++hits;
                    for (const auto &o : others) assert(!In(o, x, y));
                    // (the painted region for it holds the point too: the mask is the same shape)
                    const double depth = depths.At(sx, sy), size = resizecorner::GlowCanvas(sx, sy, W, H, arm, depth, depth);
                    const auto region = resizecorner::GlowRegion(sx, sy, W, H, arm, depth, depth);
                    assert(overlayregion::Contains(region, 0.5 + (x - sx * W / 2) / size, 0.5 + (y - sy * H / 2) / size));
                }
            assert(hits > 0);   // (the edges with room still have their band)
        }
        // two side by side: a point in the gap is one's or the other's, never both
        const double W2 = 0.9;
        const auto left = bandclear::Capped(bandclear::Room(W, H, {{W / 2 + gap, W / 2 + gap + W2, -H / 2, H / 2, false}}, thin), out, cornerOut);
        const auto right = bandclear::Capped(bandclear::Room(W2, H, {{-W2 / 2 - gap - W, -W2 / 2 - gap, -H / 2, H / 2, false}}, thin), out, cornerOut);
        for (double x = W / 2 - 0.05; x <= W / 2 + gap + 0.05; x += 0.0009)
            for (double y = -H / 2 - 0.2; y <= H / 2 + 0.2; y += 0.013) {
                int sx, sy;
                const double x2 = x - (W / 2 + gap + W2 / 2);   // the same point on the right one's surface
                const bool a = resizecorner::GlowHit(W, H, arm, left, x, y, &sx, &sy);
                const bool b = resizecorner::GlowHit(W2, H, resizecorner::GlowArm(W2, H), right, x2, y, &sx, &sy);
                assert(!(a && b) || Near(x, W / 2 + gap / 2));   // (the middle line alone is both's)
            }
    }
    // an edge with no room: no hit past it and none coming up to it, the other edges as they were
    const auto none = bandclear::Capped(bandclear::Room(W, H, {{W / 2, W / 2 + 1.0, -H / 2, H / 2, false}}, thin), out, cornerOut);
    int sx = 0, sy = 0;
    assert(!resizecorner::GlowHit(W, H, arm, none, W / 2 + 0.001, 0, &sx, &sy));
    assert(!resizecorner::GlowHit(W, H, arm, none, W / 2, 0, &sx, &sy));
    assert(resizecorner::EdgeNear(W, H, none, W / 2 - 0.002, 0, &sx, &sy) == 0);
    assert(resizecorner::GlowHit(W, H, arm, none, -W / 2 - 0.05, 0, &sx, &sy) && sx == -1 && sy == 0);
    assert(resizecorner::EdgeNear(W, H, none, -W / 2 + 0.002, 0, &sx, &sy) > 0 && sx == -1);
    std::cout << "ok band room: half the gap beside an edge, none across it, corners, a thin band over a panel behind, no hit on a neighbour\n";
    return 0;
}
