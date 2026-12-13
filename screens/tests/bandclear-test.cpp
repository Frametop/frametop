#include "../bandclear.h"
#include "../bandfootprint.h"
#include "../resizecorner.h"
#include <cassert>
#include <cmath>
#include <iostream>

namespace {
bool Near(double a, double b) { return std::fabs(a - b) < 1e-9; }
bool In(const bandclear::Other &o, double u, double v) { return u > o.u0 && u < o.u1 && v > o.v0 && v < o.v1; }

// A flat panel in the room (vrbandroom.cpp's, without OpenVR): its middle, x and y axes, half sizes.
struct Flat {
    double c[3], x[3], y[3], w, h;
    double n(int i) const { return x[(i + 1) % 3] * y[(i + 2) % 3] - x[(i + 2) % 3] * y[(i + 1) % 3]; }
};
Flat Turned(double cx, double cy, double cz, double yawDeg, double w, double h) {
    const double a = yawDeg * M_PI / 180;
    return {{cx, cy, cz}, {std::cos(a), 0, -std::sin(a)}, {0, 1, 0}, w, h};
}
// Where the head's line (from the origin) along `dir` meets f's plane, as f's u, v and how far; false behind.
bool Meet(const Flat &f, const double dir[3], double *u, double *v, double *t) {
    double cn = 0, dn = 0;
    for (int i = 0; i < 3; ++i) cn += f.c[i] * f.n(i), dn += dir[i] * f.n(i);
    if (std::fabs(dn) < 1e-9 || (*t = cn / dn) <= 0) return false;
    *u = *v = 0;
    for (int i = 0; i < 3; ++i) *u += (dir[i] * *t - f.c[i]) * f.x[i], *v += (dir[i] * *t - f.c[i]) * f.y[i];
    return true;
}
// o's footprint on s, seen from a head at the origin (its pieces not yet behind or not), and how much
// farther o is than s where they meet (NaN: not known).
std::vector<bandclear::Other> Pieces(const Flat &s, const Flat &o, double *depth) {
    const auto onto = [&](double cu, double cv, double *u, double *v) {
        double p[3], t;
        for (int i = 0; i < 3; ++i) p[i] = o.c[i] + cu * o.x[i] + cv * o.y[i];
        return Meet(s, p, u, v, &t);
    };
    const auto deeper = [&](double u, double v, double *d) {
        double p[3], ou, ov, t, len = 0;
        for (int i = 0; i < 3; ++i) p[i] = s.c[i] + u * s.x[i] + v * s.y[i], len += p[i] * p[i];
        if (!Meet(o, p, &ou, &ov, &t)) return false;
        *d = (t - 1) * std::sqrt(len);   // (p is t = 1 along its own line)
        return true;
    };
    std::vector<bandclear::Other> others;
    bandclear::Footprint(o.w, o.h, 2 * s.w, 2 * s.h, 1.0, 1, false, onto, deeper, depth, &others);
    return others;
}
// ...and the room it leaves s's band (1 cm thin), behind as the two judge it together (vrbandroom.cpp).
bandclear::Depths Seen(const Flat &s, const Flat &o, bool *behind = nullptr) {
    double mine, theirs;
    std::vector<bandclear::Other> others = Pieces(s, o, &mine);
    Pieces(o, s, &theirs);
    const bool b = bandclear::Behind(mine, theirs);
    for (auto &q : others) q.behind = b;
    if (behind) *behind = !others.empty() && b;
    return bandclear::Room(2 * s.w, 2 * s.h, others, 0.01);
}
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

    // one with no band of its own (its size is locked): the whole gap beside it, still none across it
    r = bandclear::Room(W, H, {{W / 2 + 0.06, W / 2 + 1.0, -H / 2, H / 2, false, true}}, thin);
    assert(Near(r.Edge(1, 0), 0.06) && Near(r.Corner(1, 1), 0.06) && r.Edge(-1, 0) == kFree);
    r = bandclear::Room(W, H, {{W / 2 - 0.2, W / 2 + 1.0, -0.1, 0.1, false, true}}, thin);
    assert(r.Edge(1, 0) == 0);

    // Capped: the band's own depth where there is room, the room where there is less
    r = bandclear::Room(W, H, {{W / 2 + 0.06, W / 2 + 1.0, -H / 2, H / 2, false}}, thin);
    const auto d = bandclear::Capped(r, 0.10, 0.13);
    assert(Near(d.Edge(1, 0), 0.03) && Near(d.Edge(-1, 0), 0.10) && Near(d.Corner(1, 1), 0.03) && Near(d.Corner(-1, 1), 0.13));
    assert(Near(d.Deepest(), 0.13));

    // The rule itself: with those depths, no point on another panel is a hit, in any layout of neighbours
    // beside it, above it and off its corners; and in a gap, a point is at most one panel's.
    const double out = 0.108, cornerOut = resizecorner::CornerOut(out), arm = resizecorner::GlowArm(W, H);
    // Resolution Lock keeps every corner, but neither the outer band nor the strip
    // over the panel's own content in a tight gap should take clicks.
    {
        int x, y;
        const auto corners = bandclear::Capped({}, out, cornerOut, true);
        for (int sx : {-1, 1}) for (int sy : {-1, 1}) {
            assert(resizecorner::GlowHit(W, H, arm, corners, sx * (W / 2 + 0.01), sy * (H / 2 + 0.01), &x, &y));
            assert(x == sx && y == sy);
            assert(!resizecorner::GlowHit(W, H, arm, corners, sx * (W / 2 + 0.01), 0, &x, &y));
            assert(!resizecorner::GlowHit(W, H, arm, corners, 0, sy * (H / 2 + 0.01), &x, &y));
            assert(!resizecorner::EdgeNear(W, H, corners, sx * (W / 2 - 0.01), 0, &x, &y));
        }
        const auto tight = bandclear::Room(W, H, {{W / 2, W, -H / 2, H / 2, false}}, thin);
        assert(tight.In(1, 0) > 0);
        assert(bandclear::Capped(tight, out, cornerOut, true).Reach(1, 0) == 0);
    }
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
                    const auto region = resizecorner::GlowRegion(sx, sy, W, H, arm, depth, depth, depths.In(sx, sy));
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
    // a narrow gap, or none (touching): the band reaches in over its own edge for the rest of `thin`, the
    // whole of it beside a panel with no band; never in over it where another lies across the edge, nor
    // past it over a panel behind (that one has its thin band out there already)
    r = bandclear::Room(W, H, {{W / 2 + 0.01, W / 2 + 1.0, -H / 2, H / 2, false}}, thin);
    assert(Near(r.Edge(1, 0), 0.005) && Near(r.In(1, 0), thin - 0.005) && Near(r.Reach(1, 0), thin) && r.In(-1, 0) == 0);
    assert(r.In(1, 1) == 0 && Near(r.Reach(1, 1), 0.005));   // (a corner doesn't: the edge does)
    r = bandclear::Room(W, H, {{W / 2, W / 2 + 1.0, -H / 2, H / 2, false}}, thin);
    assert(r.Edge(1, 0) == 0 && Near(r.In(1, 0), thin));
    r = bandclear::Room(W, H, {{W / 2 - 0.001, W / 2 + 1.0, -H / 2, H / 2, false}}, thin);   // (a hair over: still touching)
    assert(Near(r.In(1, 0), thin));
    r = bandclear::Room(W, H, {{W / 2 + 0.01, W / 2 + 1.0, -H / 2, H / 2, false, true}}, thin);
    assert(Near(r.Edge(1, 0), 0.01) && Near(r.In(1, 0), 2 * thin - 0.01));
    r = bandclear::Room(W, H, {{W / 2 + 0.01, W / 2 + 1.0, -H / 2, H / 2, true}}, thin);
    assert(Near(r.Edge(1, 0), thin) && r.In(1, 0) == 0);
    r = bandclear::Room(W, H, {{W / 2 + 0.06, W / 2 + 1.0, -H / 2, H / 2, false}}, thin);
    assert(r.In(1, 0) == 0);   // (a wide gap: all of it past the edge)
    r = bandclear::Room(W, H, {{W / 2 - 0.2, W / 2 + 1.0, -0.1, 0.1, false}, {W / 2 + 0.01, W / 2 + 1.0, 0.15, 0.3, false}}, thin);
    assert(r.Edge(1, 0) == 0 && r.In(1, 0) == 0);
    {
        const auto t = bandclear::Capped(bandclear::Room(W, H, {{W / 2, W / 2 + 1.0, -H / 2, H / 2, false}}, thin), out, cornerOut);
        int hx = 0, hy = 0;
        assert(resizecorner::GlowHit(W, H, arm, t, W / 2 - thin / 2, 0, &hx, &hy) && hx == 1 && hy == 0);
        assert(!resizecorner::GlowHit(W, H, arm, t, W / 2 - 1.5 * thin, 0, &hx, &hy));
        assert(!resizecorner::GlowHit(W, H, arm, t, W / 2 + 0.001, 0, &hx, &hy));
        const double size = resizecorner::GlowCanvas(1, 0, W, H, arm, 0, 0);
        const auto region = resizecorner::GlowRegion(1, 0, W, H, arm, 0, 0, t.In(1, 0));
        assert(overlayregion::Contains(region, 0.5 - (thin / 2) / size, 0.5) && !overlayregion::Contains(region, 0.5 - (1.5 * thin) / size, 0.5));
    }
    // two panels 1 cm apart: between them, `thin` of each side's to aim at, each side's on its own panel
    // and in its own half of the gap, and nothing that is both's
    {
        const double g = 0.01, W2 = 0.9;
        const auto left = bandclear::Capped(bandclear::Room(W, H, {{W / 2 + g, W / 2 + g + W2, -H / 2, H / 2, false}}, thin), out, cornerOut);
        const auto right = bandclear::Capped(bandclear::Room(W2, H, {{-W2 / 2 - g - W, -W2 / 2 - g, -H / 2, H / 2, false}}, thin), out, cornerOut);
        double a = 0, b = 0;
        const double step = 0.0001;
        for (double x = W / 2 - 0.05; x <= W / 2 + g + 0.05; x += step) {
            int hx, hy;
            const bool ha = resizecorner::GlowHit(W, H, arm, left, x, 0, &hx, &hy);
            const bool hb = resizecorner::GlowHit(W2, H, resizecorner::GlowArm(W2, H), right, x - (W / 2 + g + W2 / 2), 0, &hx, &hy);
            assert(!(ha && hb) || std::fabs(x - (W / 2 + g / 2)) < step);
            a += ha * step, b += hb * step;
        }
        assert(std::fabs(a - thin) < 0.001 && std::fabs(b - thin) < 0.001);
    }
    // an edge with no room: no hit past it and none coming up to it, the other edges as they were
    const auto none = bandclear::Capped(bandclear::Room(W, H, {{W / 2 - 0.2, W / 2 + 1.0, -H / 2, H / 2, false}}, thin), out, cornerOut);
    int sx = 0, sy = 0;
    assert(!resizecorner::GlowHit(W, H, arm, none, W / 2 + 0.001, 0, &sx, &sy));
    assert(!resizecorner::GlowHit(W, H, arm, none, W / 2 - 0.001, 0, &sx, &sy));
    assert(resizecorner::EdgeNear(W, H, none, W / 2 - 0.002, 0, &sx, &sy) == 0);
    assert(resizecorner::GlowHit(W, H, arm, none, -W / 2 - 0.05, 0, &sx, &sy) && sx == -1 && sy == 0);
    assert(resizecorner::EdgeNear(W, H, none, -W / 2 + 0.002, 0, &sx, &sy) > 0 && sx == -1);
    std::cout << "ok band room: half the gap beside an edge, none across it, corners, a thin band over a panel behind, no hit on a neighbour, a narrow gap's band in over its own edge\n";

    // A bar past the bottom edge, 30 cm long and 5 cm deep from 1 cm under the panel; `keep`: its top 1 cm.
    const bandclear::Rect bar{-0.15, 0.15, -H / 2 - 0.06, -H / 2 - 0.01}, keep{-0.15, 0.15, -H / 2 - 0.02, -H / 2 - 0.01};
    const auto area = [](const std::vector<bandclear::Rect> &rs) {
        double a = 0;
        for (const auto &q : rs) a += (q.u1 - q.u0) * (q.v1 - q.v0);
        return a;
    };
    const auto on = [](const std::vector<bandclear::Rect> &rs, double u, double v) {
        for (const auto &q : rs)
            if (u >= q.u0 && u <= q.u1 && v >= q.v0 && v <= q.v1) return true;
        return false;
    };
    // nothing under it, or only a panel behind: all of it
    assert(Near(area(bandclear::Uncovered(bar, {}, keep)), 0.3 * 0.05));
    assert(bandclear::Uncovered(bar, {{-1, 1, -H / 2 - 0.6, -H / 2 - 0.04, true}}, keep).size() == 1);
    // a panel 4 cm under this one: the bar keeps what is in the gap, the rest is that panel's
    auto left = bandclear::Uncovered(bar, {{-1, 1, -H / 2 - 0.6, -H / 2 - 0.04, false}}, keep);
    assert(on(left, 0, -H / 2 - 0.03) && !on(left, 0, -H / 2 - 0.045) && !on(left, 0.1, -H / 2 - 0.059));
    // a panel right under this one (touching): the strip along the edge stays the bar's, no more
    left = bandclear::Uncovered(bar, {{-1, 1, -H / 2 - 0.6, -H / 2, false}}, keep);
    assert(on(left, 0, -H / 2 - 0.015) && !on(left, 0, -H / 2 - 0.03));
    // one under its right end only: the left of it whole
    left = bandclear::Uncovered(bar, {{0.05, 1, -H / 2 - 0.6, -H / 2 - 0.03, false}}, keep);
    assert(on(left, -0.1, -H / 2 - 0.055) && !on(left, 0.1, -H / 2 - 0.055) && on(left, 0.1, -H / 2 - 0.025));

    // past one edge, within its length
    assert(Near(bandclear::PastEdge(W, H, W / 2 + 0.03, 0.1, &sx, &sy), 0.03) && sx == 1 && sy == 0);
    assert(Near(bandclear::PastEdge(W, H, -0.2, -H / 2 - 0.02, &sx, &sy), 0.02) && sx == 0 && sy == -1);
    assert(bandclear::PastEdge(W, H, 0.1, 0.1, &sx, &sy) < 0 && bandclear::PastEdge(W, H, W / 2 + 0.01, H / 2 + 0.01, &sx, &sy) < 0);

    // The sharp style's target at the bottom right corner, a panel 4 cm to the right (2 cm of room): nothing
    // of it further right than that, its stroke under the bottom edge as it was.
    const resizecorner::Style style;
    const double size = resizecorner::Canvas(style);
    const auto whole = resizecorner::Target(style, 1, -1), cut = resizecorner::Within(whole, size, 1, -1, 0.02, size);
    assert(!cut.empty() && cut.size() < whole.size());
    for (double x = 0; x <= 1; x += 0.004)
        for (double y = 0; y <= 1; y += 0.004) {
            const bool w = overlayregion::Contains(whole, x, y), c = overlayregion::Contains(cut, x, y);
            assert(!c || w);                                   // never more than the whole target
            assert(!c || (x - 0.5) * size <= 0.02 + 1e-9);     // none past the room
            if (w && x <= 0.5) assert(c);                      // what's under the panel's own span stays
        }
    assert(resizecorner::Within(whole, size, 1, -1, size, size).size() == whole.size());
    // A neighbour beside only the last centimetre of the right edge, at its top (the two a hair over each
    // other at the corner): the top right corner gives way, as for one off the corner, the edge keeps its band.
    {
        const auto sl = bandclear::Room(W, H, {{W / 2 + 0.04, W / 2 + 0.6, H / 2 - 0.01, H / 2 + 0.4, false}}, thin);
        assert(sl.Edge(1, 0) == kFree && Near(sl.Corner(1, 1), 0.02) && Near(sl.Off(1, 1), 0.02));
        assert(sl.Corner(1, -1) == kFree && sl.Edge(0, 1) == kFree);
        // ...one beside more of it limits the edge, and Off (the sharp corner's, with no panel off the corner) doesn't
        const auto more = bandclear::Room(W, H, {{W / 2 + 0.04, W / 2 + 0.6, H / 2 - 0.05, H / 2 + 0.4, false}}, thin);
        assert(Near(more.Edge(1, 0), 0.02) && Near(more.Corner(1, 1), 0.02) && more.Off(1, 1) == kFree);
    }
    // Behind as two panels judge it together: never each behind the other, whatever each saw on its own.
    for (int k = 0; k < 2000; ++k) {
        const double a = std::sin(k * 1.7) * 0.3, b = std::cos(k * 2.3) * 0.3;
        const double na = k % 5 == 0 ? std::nan("") : a, nb = k % 7 == 0 ? std::nan("") : b;
        assert(!(bandclear::Behind(na, nb) && bandclear::Behind(nb, na)));
    }
    assert(bandclear::Behind(0.1, -0.1) && !bandclear::Behind(-0.1, 0.1) && !bandclear::Behind(std::nan(""), std::nan("")));
    assert(!bandclear::Behind(0.2, 0.15));   // (each saw the other farther: turned across each other, level as one)
    std::cout << "ok kept clear: a bar's hit area less what lies over a panel, past one edge, the sharp target cut to the room\n";

    // Which edges face for a grab between two (vrresizeboth.cpp). Two panels on an arc round the head
    // (layout_geometry's chain: each turned to face it), their centres `deg` apart: a's right edge and
    // b's left face however far round, up to the widest a chain makes; a row facing one way does too.
    const auto facing = [](double ax, double az, double ayaw, double bx, double bz, double byaw, int sxA, int sxB, int syB) {
        // (a panel turned by yaw about the vertical: its x axis, y up)
        const double xa[3] = {std::cos(ayaw), 0, -std::sin(ayaw)}, xb[3] = {std::cos(byaw), 0, -std::sin(byaw)};
        const double up[3] = {0, 1, 0};
        double outA[3], outB[3];
        for (int i = 0; i < 3; ++i) outA[i] = sxA * xa[i], outB[i] = sxB * xb[i] + syB * up[i];
        const double ab[3] = {bx - ax, 0, bz - az};
        // (b's edge runs up the panel on its left or right, along its x on its top or bottom)
        const double *alongB = syB ? xb : up;
        return bandclear::Facing(outA, up, outB, alongB, ab);
    };
    for (double deg : {10.0, 45.0, 50.0, 75.0, 120.0, 150.0}) {
        const double h = deg / 2 * M_PI / 180, r = 2;
        // (a on the left at -h, b on the right at +h, both facing the head at the origin, -z ahead)
        assert(facing(-r * std::sin(h), -r * std::cos(h), h, r * std::sin(h), -r * std::cos(h), -h, 1, -1, 0));
        assert(!facing(-r * std::sin(h), -r * std::cos(h), h, r * std::sin(h), -r * std::cos(h), -h, 1, 1, 0));   // b's far edge
        assert(!facing(-r * std::sin(h), -r * std::cos(h), h, r * std::sin(h), -r * std::cos(h), -h, -1, -1, 0));  // a's far edge
    }
    assert(facing(-1, -2, 0, 1, -2, 0, 1, -1, 0));          // a row, side by side
    assert(!facing(-1, -2, 0, 1, -2, 0, 1, 0, -1));         // b's bottom edge, beside a's right: they run across
    assert(!facing(1, -2, 0, -1, -2, 0, 1, -1, 0));         // b on a's other side
    {
        // a's top edge and the left edge of b, above it and turned 65 degrees: they run across each other,
        // which ever one the grab starts from.
        const double up[3] = {0, 1, 0}, xa[3] = {1, 0, 0}, xb[3] = {std::cos(65 * M_PI / 180), 0, std::sin(65 * M_PI / 180)};
        const double leftB[3] = {-xb[0], -xb[1], -xb[2]}, ab[3] = {0.3, 1, 0.1}, ba[3] = {-0.3, -1, -0.1};
        assert(!bandclear::Facing(up, xa, leftB, up, ab));
        assert(!bandclear::Facing(leftB, up, up, xa, ba));
    }
    {
        // b beside a's right edge but tipped back 90 degrees: its left edge runs away from the head, a's runs
        // up. Neither one's outward lies along the other's run, but the runs cross: not a pair.
        const double x[3] = {1, 0, 0}, nx[3] = {-1, 0, 0}, up[3] = {0, 1, 0}, z[3] = {0, 0, 1}, ab[3] = {1.2, 0, 0};
        assert(!bandclear::Facing(x, up, nx, z, ab));
        assert(bandclear::Facing(x, up, nx, up, ab));
    }
    std::cout << "ok facing: an arc's panels however far round, not an edge that runs across or faces away\n";

    // Another panel's footprint, seen from the head (bandfootprint.h), with flat panels round it.
    {
        // A window 10 cm in front of a desktop, off to the side of it: the desktop is behind it all round,
        // so every edge and corner keeps the thin band, whichever side of the desktop's middle it is.
        for (double deg : {18.0, 12.0, -18.0}) {   // (the desktop reaches 26 degrees out, the window 7 each side of its middle)
            const double a = deg * M_PI / 180;
            const Flat desk = Turned(0, 0, -2, 0, 0.976, 0.55);
            const Flat win = Turned(1.9 * std::sin(a), 0, -1.9 * std::cos(a), -deg, 0.225, 0.175);
            bool behind = false;
            const bandclear::Depths r = Seen(win, desk, &behind);
            assert(behind);
            for (int sx : {-1, 0, 1})
                for (int sy : {-1, 0, 1})
                    if (sx || sy) assert(Near(r.At(sx, sy), 0.01));
        }
        // ...and the desktop's own bands: the window lies within it, past none of its edges.
        assert(Seen(Turned(0, 0, -2, 0, 0.976, 0.55), Turned(0.59, 0, -1.81, -18, 0.225, 0.175)).Deepest() == bandclear::kFree);

        // A panel off this one's bottom right corner and turned 70 degrees away, its far edge behind the head:
        // on this panel's surface it runs off toward the horizon, but within reach of this panel it stays off
        // the corner, 12.5 cm below and 2 cm right of it, so only that corner gives way.
        const double yaw = -70 * M_PI / 180;
        const Flat upper = Turned(0, 0.6, -1.5, 0, 0.75, 0.425);
        const Flat lower = Turned(0.77 + 0.9 * std::cos(yaw), -0.375, -1.5 - 0.9 * std::sin(yaw), -70, 0.9, 0.425);
        const bandclear::Depths below = Seen(upper, lower);
        for (int sx : {-1, 0, 1})
            for (int sy : {-1, 0, 1})
                if ((sx || sy) && !(sx == 1 && sy == -1)) assert(below.At(sx, sy) == bandclear::kFree);
        assert(below.Corner(1, -1) > 0.04 && below.Corner(1, -1) < 0.05);   // (half its gap below, the larger)

        // Two panels on an arc round the head, 4 cm apart at their edges (seen on either's surface): each
        // band has half the gap.
        const double r = 2, half = 0.6, h = std::atan(half / r) + 0.04 * r / (r * r + half * half) / 2;
        const Flat left = Turned(-r * std::sin(h), 0, -r * std::cos(h), h * 180 / M_PI, half, 0.4);
        const Flat right = Turned(r * std::sin(h), 0, -r * std::cos(h), -h * 180 / M_PI, half, 0.4);
        bool lb = true, rb = true;
        const double toRight = Seen(left, right, &lb).Edge(1, 0), toLeft = Seen(right, left, &rb).Edge(-1, 0);
        assert(!lb && !rb);
        assert(toRight > 0.015 && toRight < 0.025 && Near(toRight, toLeft));

        // A panel flush beside this one, a little turned: beside it, not behind it.
        bool fb = true;
        Seen(Turned(0, 0, -2, 0, 0.6, 0.4), Turned(0.62 + 0.6 * std::cos(-10 * M_PI / 180), 0, -2 + 0.6 * std::sin(10 * M_PI / 180), -10, 0.6, 0.4), &fb);
        assert(!fb);
    }
    {
        // A cut lands on its line exactly: a hair past it, a piece in a corner cell lay across the edge
        // beside it and took that edge's band (council, 2026-11-30: about half of all cuts did).
        for (int k = 0; k < 1000; ++k) {
            const double at = 0.6 + k * 1e-4, a = at - 0.013 * (1 + k % 7), b = at + 0.37 * (1 + k % 5);
            bandclear::Outline tri;
            tri.push_back({a, -0.2 - k * 1e-5}), tri.push_back({b, 0.1}), tri.push_back({a, 0.3});
            for (const auto &q : bandclear::ClipHalf(tri, 0, at, true)) assert(q.u >= at);
            for (const auto &q : bandclear::ClipHalf(tri, 0, at, false)) assert(q.u <= at);
            bandclear::Outline lying;   // (the same, turned onto its side)
            for (const auto &q : tri) lying.push_back({q.v, q.u});
            for (const auto &q : bandclear::ClipHalf(lying, 1, at, true)) assert(q.v >= at);
        }
        // The nearest point of an outline that is only a line, the point off its end: the line's end.
        bandclear::Outline line;
        line.push_back({0.5, 0}), line.push_back({1.0, 0}), line.push_back({1.5, 0});
        const bandclear::Point end = bandclear::Nearest(line, {0, 0});
        assert(Near(end.u, 0.5) && Near(end.v, 0));
    }
    {
        // Panels near each other at random, turned every way round the vertical: never each behind the other.
        int both = 0, one = 0;
        for (int k = 0; k < 3000; ++k) {
            const auto r = [&](int i) { return std::fmod(std::fabs(std::sin(k * 12.9898 + i * 78.233) * 43758.5453), 1.0); };
            const Flat a = Turned(r(0) - 0.5, 0, -1.5 - r(1), 120 * (r(2) - 0.5), 0.2 + 0.4 * r(3), 0.3);
            const Flat b = Turned(r(4) - 0.5, 0.2 * (r(5) - 0.5), -1.5 - r(6), 120 * (r(7) - 0.5), 0.2 + 0.4 * r(8), 0.3);
            bool ab = false, ba = false;
            Seen(a, b, &ab), Seen(b, a, &ba);
            both += ab && ba, one += ab != ba;
        }
        assert(both == 0 && one > 100);
    }
    {
        // A curved neighbour's edge bulging toward this panel between its corners: its corners alone missed
        // the bulge; points along each edge find it.
        const double w = 0.4, h = 0.3;
        const auto bulge = [&](double cu, double cv, double *u, double *v) {
            *u = cu + (cu > 0 ? 0.1 : -0.1) * std::cos(M_PI / 2 * cv / h), *v = cv;
            return true;
        };
        const auto widest = [](const bandclear::Outline &o) { double m = -1e9; for (const auto &q : o) m = std::max(m, q.u); return m; };
        assert(Near(widest(bandclear::Project(w, h, bulge, 1)), w));
        assert(widest(bandclear::Project(w, h, bulge, 4)) > w + 0.09);
        // A tightly curved one whose corners all miss this surface, its edges' middles not: found by them.
        const auto cornersMiss = [&](double cu, double cv, double *u, double *v) {
            *u = cu, *v = cv;
            return !(std::fabs(cu) > 0.9 * w && std::fabs(cv) > 0.9 * h);
        };
        assert(bandclear::Project(w, h, cornersMiss, 1).empty());
        assert(bandclear::Project(w, h, cornersMiss, 4).size() >= 8);
    }
    std::cout << "ok footprint: behind where the panels meet, the outline cut to each side and corner, an arc's half gaps\n";
    return 0;
}
