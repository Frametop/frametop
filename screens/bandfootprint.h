// Another panel's footprint on a panel's surface, for bandclear.h's rule: where the other panel lies, seen
// from the head, past each of this panel's edges and corners, and whether it is behind this one there.
// ft-screens' vrbandroom.cpp gives it the head's lines through the two panels; bandclear-test gives it
// flat panels round a head at the origin.
//   The footprint is an outline, not a rectangle round it. A panel turned away (an arc's, beside a flat
// one) or below and turned reaches off toward the horizon on this panel's surface, kilometres out; a
// rectangle round that reached across edges the panel is nowhere near (council, 2026-11-30). So the outline
// is cut to each side and corner of this panel, out to `reach`, and each piece is a rectangle of its own.
#pragma once
#include "bandclear.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace bandclear {

struct Point {
    double u, v;
};
// An outline, kept on the stack: every tick, for every pair of panels, it's cut nine ways. Up to 32 points
// round the edge, each giving way to two at most, and each cut adds a point per edge it crosses: 96 is
// more than an outline reaches (a point past that is dropped).
struct Outline {
    Point p[96];
    int n = 0;
    void push_back(Point q) { if (n < 96) p[n++] = q; }
    size_t size() const { return size_t(n); }
    bool empty() const { return n == 0; }
    const Point &operator[](size_t i) const { return p[i]; }
    const Point *begin() const { return p; }
    const Point *end() const { return p + n; }
};

// The other panel's outline on this one's surface: points round its edge (±w, ±h on it, `segments` to an
// edge from corner to corner), each along the head's line by `onto(cu, cv, &u, &v)`, false where the line
// never meets the surface. More than its corners where either panel is curved: there a straight line
// between two corners on this surface cut across cells the edge never reaches, and missed a curved
// panel's bulge (council, 2026-11-30). A point whose line misses gives way to the farthest point toward
// it along the edge from each neighbour that meets it (halving `steps` times, to a thousandth of the way:
// a curved panel's surface ends a couple of centimetres past its edge when it's curved round nearly half
// a circle, and a neighbour flush there must still be found). Empty when no point's line meets it.
template <class Onto>
Outline Project(double w, double h, Onto onto, int segments = 1, int steps = 10) {
    segments = std::clamp(segments, 1, 8);
    const int n = 4 * segments;
    const double cu[5] = {-w, w, w, -w, -w}, cv[5] = {-h, -h, h, h, -h};
    double ru[32], rv[32];
    Point at[32];
    bool hit[32];
    for (int i = 0; i < n; ++i) {
        const int c = i / segments;
        const double t = double(i % segments) / segments;
        ru[i] = cu[c] + (cu[c + 1] - cu[c]) * t, rv[i] = cv[c] + (cv[c + 1] - cv[c]) * t;
        hit[i] = onto(ru[i], rv[i], &at[i].u, &at[i].v);
    }
    Outline out;
    const auto toward = [&](int from, int to) {
        double lo = 0, hi = 1;
        Point last = at[from];
        bool moved = false;
        for (int k = 0; k < steps; ++k) {
            const double t = (lo + hi) / 2;
            Point q;
            if (onto(ru[from] + (ru[to] - ru[from]) * t, rv[from] + (rv[to] - rv[from]) * t, &q.u, &q.v)) lo = t, last = q, moved = true;
            else hi = t;
        }
        if (moved) out.push_back(last);
    };
    for (int i = 0; i < n; ++i) {
        const int prev = (i + n - 1) % n, next = (i + 1) % n;
        if (hit[i]) {
            out.push_back(at[i]);
            continue;
        }
        if (hit[prev]) toward(prev, i);
        if (hit[next]) toward(next, i);
    }
    return out;
}

// The outline on one side of u = `at` (axis 0) or v = `at` (axis 1): above it or below.
inline Outline ClipHalf(const Outline &p, int axis, double at, bool above) {
    Outline out;
    const auto val = [&](const Point &q) { return axis ? q.v : q.u; };
    const auto in = [&](const Point &q) { return above ? val(q) >= at : val(q) <= at; };
    for (size_t i = 0; i < p.size(); ++i) {
        const Point &a = p[i], &b = p[(i + 1) % p.size()];
        if (in(a)) out.push_back(a);
        if (in(a) != in(b)) {   // (on the line itself, exactly: a point a hair past it lay across the edge)
            const double t = (at - val(a)) / (val(b) - val(a));
            out.push_back(axis ? Point{a.u + (b.u - a.u) * t, at} : Point{at, a.v + (b.v - a.v) * t});
        }
    }
    return out;
}
inline Outline Clip(Outline p, double u0, double u1, double v0, double v1) {
    p = ClipHalf(p, 0, u0, true), p = ClipHalf(p, 0, u1, false);
    p = ClipHalf(p, 1, v0, true), p = ClipHalf(p, 1, v1, false);
    return p;
}

// The point of an outline nearest `to`: `to` itself inside it (an outline that's only a line has no inside).
inline Point Nearest(const Outline &p, Point to) {
    if (p.empty()) return to;
    bool inside = false;
    Point best = p[0];
    double bestD = 1e300;
    for (size_t i = 0; i < p.size(); ++i) {
        const Point &a = p[i], &b = p[(i + 1) % p.size()];
        if ((a.v > to.v) != (b.v > to.v) && to.u < a.u + (b.u - a.u) * (to.v - a.v) / (b.v - a.v)) inside = !inside;
        const double eu = b.u - a.u, ev = b.v - a.v, len = eu * eu + ev * ev;
        const double t = len > 0 ? std::clamp(((to.u - a.u) * eu + (to.v - a.v) * ev) / len, 0.0, 1.0) : 0;
        const Point q{a.u + eu * t, a.v + ev * t};
        const double d = (q.u - to.u) * (q.u - to.u) + (q.v - to.v) * (q.v - to.v);
        if (d < bestD) bestD = d, best = q;
    }
    return inside ? to : best;
}

// The other panel (half sizes w, h) beside this one (W by H) as Others, one for each side and corner of
// this panel its outline reaches within `reach` of it; false when none does. `depth`: how much farther the
// other panel is than this one where the two meet, along the head's line through the point of the outline
// nearest this panel's middle (`deeper(u, v, &d)`: that, along the line through this one's point u, v;
// false where the line misses the other), NaN when no line tells; the caller judges `behind` from it and
// the other's own (bandclear::Behind) and sets it on the pieces. A panel judged at its own middle was wrong
// both ways: a window in front of a screen, off the screen's middle, wasn't in front (the line from the
// screen's middle meets the window's surface only far out past it), and a flat panel flush beside a curved
// one was behind it.
template <class Onto, class Deeper>
bool Footprint(double w, double h, double W, double H, double reach, int segments, bool bandless, Onto onto, Deeper deeper,
               double *depth, std::vector<Other> *out) {
    *depth = std::nan("");
    const Outline whole = Project(w, h, onto, segments);
    const double us[4] = {-W / 2 - reach, -W / 2, W / 2, W / 2 + reach}, vs[4] = {-H / 2 - reach, -H / 2, H / 2, H / 2 + reach};
    const Outline nearby = Clip(whole, us[0], us[3], vs[0], vs[3]);
    if (nearby.size() < 3) return false;
    const Point at = Nearest(nearby, {0, 0});
    double d, u, v;
    if (deeper(at.u, at.v, &d) || (onto(0, 0, &u, &v) && deeper(u, v, &d))) *depth = d;   // (the line misses it: by its middle)
    bool any = false;
    for (int i = 0; i < 3; ++i) {
        const Outline strip = ClipHalf(ClipHalf(nearby, 0, us[i], true), 0, us[i + 1], false);
        if (strip.size() < 3) continue;
        for (int j = 0; j < 3; ++j) {
            if (i == 1 && j == 1) continue;   // (over this panel itself: no band there)
            const Outline piece = ClipHalf(ClipHalf(strip, 1, vs[j], true), 1, vs[j + 1], false);
            if (piece.size() < 3) continue;
            Other r{1e300, -1e300, 1e300, -1e300, false, bandless};
            for (const Point &q : piece) r.u0 = std::min(r.u0, q.u), r.u1 = std::max(r.u1, q.u), r.v0 = std::min(r.v0, q.v), r.v1 = std::max(r.v1, q.v);
            if (r.u1 - r.u0 < 1e-6 || r.v1 - r.v0 < 1e-6) continue;
            out->push_back(r);
            any = true;
        }
    }
    return any;
}

}  // namespace bandclear
