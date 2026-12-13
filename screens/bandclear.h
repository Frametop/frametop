// How deep a panel's resize band may go past each of its edges and corners, with other panels near it.
// A band never lies over another panel, and in a gap between two each band gets half, so neither lies
// over the other's (user, 2026-11-30: "make it a priority that we can click on displays, even if there
// are two displays that are close together ... the overlay for dragging to expand the display will
// overlap onto the display of one or the other, preventing you from being able to click on edges").
// One exception: over a panel that is behind this one (a window floating in front of a screen), a thin
// band stays, or there would be no resizing it by a laser at all.
//   The same goes for what else hangs past a panel's edge: the sharp corner style's target is cut to the
// room (resizecorner.h's Within), the grab bar past the edge gives up what lies over another panel
// (Uncovered), and a hand's pinch out past an edge is the other panel's on its ground (handclear.h). And
// where two panels' bands would lie over each other, a grab there resizes both (vrresizeboth.cpp).
//   All on the panel's own surface: u right, v up, metres from its centre. ft-screens' vrbandroom.cpp
// finds the other panels there; resizecorner.h's glow takes the depths.
#pragma once
#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace bandclear {
constexpr double kFree = 1e9;   // no panel near: as deep as the band likes
// Two surfaces within this of each other along a line from the head (or a laser) are level: neither is
// behind the other (vrbandroom.cpp, vrresizeboth.cpp).
constexpr double kLevel = 0.03;
// A neighbour beside no more than this of an edge, at its end, gives way to that corner, not the edge:
// two panels a hair over each other at a corner took a whole edge's band (council, 2026-11-30).
constexpr double kSliver = 0.02;
// Two panels this far over each other at an edge still only touch (tiles set side by side): the band there
// may reach in over its own panel's edge (Room's `in`).
constexpr double kTouch = 0.002;

// Whether the other panel is behind this one: `mine`, how much farther it is than this one where they
// meet seen from this one, and `theirs`, the same seen from it (NaN: not known). The two are judged at
// different spots, so two panels turned across each other could each have been behind the other, each
// with a band over the other: as one, they never are.
inline bool Behind(double mine, double theirs) {
    double sum = 0;
    int n = 0;
    if (!std::isnan(mine)) sum += mine, ++n;
    if (!std::isnan(theirs)) sum -= theirs, ++n;
    return n > 0 && sum / n > kLevel;
}

// A depth past each edge and each corner. Index 0 is the left or the bottom, 1 the right or the top.
struct Depths {
    double side[2][2] = {{kFree, kFree}, {kFree, kFree}};     // [0]: left, right; [1]: bottom, top
    double corner[2][2] = {{kFree, kFree}, {kFree, kFree}};   // [left, right][bottom, top]
    double off[2][2] = {{kFree, kFree}, {kFree, kFree}};      // ...of that, what a panel off the corner leaves
    double in[2][2] = {{0, 0}, {0, 0}};                        // how far an edge's band reaches in over its own panel
    // (sx, sy as the resize handle's: -1, 0 or 1 each way; an edge has one of them 0)
    double Edge(int sx, int sy) const { return sx ? side[0][sx > 0] : side[1][sy > 0]; }
    double Corner(int sx, int sy) const { return corner[sx > 0][sy > 0]; }
    double Off(int sx, int sy) const { return off[sx > 0][sy > 0]; }
    double At(int sx, int sy) const { return sx && sy ? Corner(sx, sy) : Edge(sx, sy); }
    double In(int sx, int sy) const { return sx && sy ? 0 : sx ? in[0][sx > 0] : in[1][sy > 0]; }
    // (how wide a band there is to aim at, past the edge and in over it)
    double Reach(int sx, int sy) const { return At(sx, sy) + In(sx, sy); }
    double Deepest() const {
        double d = 0;
        for (int a = 0; a < 2; ++a)
            for (int e = 0; e < 2; ++e) d = std::max({d, side[a][e], corner[a][e]});
        return d;
    }
};
inline Depths Even(double edge, double corner) {
    Depths d;
    for (int a = 0; a < 2; ++a)
        for (int e = 0; e < 2; ++e) d.side[a][e] = edge, d.corner[a][e] = corner;
    return d;
}
// The band's depths: `edge` and `corner` deep, no deeper than the room there is.
inline Depths Capped(const Depths &room, double edge, double corner, bool cornersOnly = false) {
    Depths d;
    for (int a = 0; a < 2; ++a)
        for (int e = 0; e < 2; ++e) {
            d.corner[a][e] = std::min(corner, room.corner[a][e]);
            d.side[a][e] = cornersOnly ? 0 : std::min(edge, room.side[a][e]);
            d.in[a][e] = cornersOnly ? 0 : room.in[a][e];
        }
    return d;
}

// Another panel's rectangle on this one's surface. `behind`: this panel is in front of it. `bandless`: it
// has no resize band of its own (its size is locked, or it is glued to another), so a gap to it is all this panel's.
struct Other {
    double u0, u1, v0, v1;
    bool behind;
    bool bandless = false;
};

// The room past each edge and corner of a panel W by H. A panel beside an edge (it shares some of the
// edge's length) leaves half the gap to it (all of it when it has no band), none when it lies across the edge; one off a corner only
// (past both of its edges) leaves that corner half the larger of its two gaps, which keeps the corner's
// L off it. A corner has no more room than its two edges. Over a panel behind: `thin` at least. One beside
// no more than kSliver of an edge, at its end, leaves that room to the corner there instead of the edge.
//   And a band is never thinner than `thin` to aim at: where a gap leaves an edge less (two panels a
// centimetre apart had a band too thin to hit, or none: user, 2026-11-30, "if two displays' edges are too
// close to each other, you can't resize either until you move them further away"), the band reaches in
// over its own panel's edge for the rest (`in`), so between two there's at least twice `thin` to aim at,
// each panel's half on its own side; with no band beside it (bandless), the whole of that is this one's.
// Not where another panel lies across the edge: that one is under it there.
inline Depths Room(double W, double H, const std::vector<Other> &others, double thin) {
    Depths r;
    bool crossed[2][2] = {{false, false}, {false, false}};
    const double lo[2] = {-W / 2, -H / 2}, hi[2] = {W / 2, H / 2};
    for (const Other &o : others) {
        const double o0[2] = {o.u0, o.v0}, o1[2] = {o.u1, o.v1};
        bool across[2];    // shares some of this panel's span that way
        double gap[2][2];  // how far past that edge it starts (0: it lies across the edge); negative: it isn't past it
        for (int a = 0; a < 2; ++a) {
            across[a] = o0[a] < hi[a] && o1[a] > lo[a];
            gap[a][0] = o0[a] < lo[a] ? std::max(0.0, lo[a] - o1[a]) : -1;
            gap[a][1] = o1[a] > hi[a] ? std::max(0.0, o0[a] - hi[a]) : -1;
        }
        const bool apart[2][2] = {{lo[0] - o1[0] > -kTouch, o0[0] - hi[0] > -kTouch}, {lo[1] - o1[1] > -kTouch, o0[1] - hi[1] > -kTouch}};
        const auto room = [&](double g) {
            const double share = o.bandless ? g : g / 2;
            return o.behind ? std::max(share, thin) : share;
        };
        for (int a = 0; a < 2; ++a)
            for (int e = 0; e < 2; ++e) {
                if (gap[a][e] < 0 || !across[1 - a]) continue;
                const int b = 1 - a;
                const double from = std::max(o0[b], lo[b]), to = std::min(o1[b], hi[b]);   // the part of the edge it's beside
                const int end = to - from >= kSliver ? -1 : to >= hi[b] - kSliver ? 1 : from <= lo[b] + kSliver ? 0 : -1;
                if (end < 0) {
                    r.side[a][e] = std::min(r.side[a][e], room(gap[a][e]));
                    if (!apart[a][e]) crossed[a][e] = true;
                    else r.in[a][e] = std::max(r.in[a][e], (o.bandless ? 2 * thin : thin) - room(gap[a][e]));
                    continue;
                }
                double &c = a == 0 ? r.corner[e][end] : r.corner[end][e], &f = a == 0 ? r.off[e][end] : r.off[end][e];
                c = std::min(c, room(gap[a][e])), f = std::min(f, room(gap[a][e]));
            }
        if (across[0] || across[1]) continue;
        for (int x = 0; x < 2; ++x)
            for (int y = 0; y < 2; ++y)
                if (gap[0][x] >= 0 && gap[1][y] >= 0) {
                    const double g = room(std::max(gap[0][x], gap[1][y]));
                    r.corner[x][y] = std::min(r.corner[x][y], g), r.off[x][y] = std::min(r.off[x][y], g);
                }
    }
    for (int x = 0; x < 2; ++x)
        for (int y = 0; y < 2; ++y) r.corner[x][y] = std::min({r.corner[x][y], r.side[0][x], r.side[1][y]});
    for (int a = 0; a < 2; ++a)
        for (int e = 0; e < 2; ++e)
            if (crossed[a][e]) r.in[a][e] = 0;
    return r;
}

// A rectangle on the panel's surface.
struct Rect {
    double u0, u1, v0, v1;
};
// What of `whole` (a control that hangs past its panel's edge: the grab bar) no other panel lies under, as
// rectangles: there a laser, the 3D mouse or a hand is on that panel, not on the control over it. Over a
// panel behind this one the control stays whole, as the one in front. `keep`, a strip of it, stays the
// control's whatever lies under it, so there is always some of it to take hold of.
inline std::vector<Rect> Uncovered(const Rect &whole, const std::vector<Other> &others, const Rect &keep) {
    std::vector<Rect> left{whole};
    bool cut = false;
    for (const Other &o : others) {
        if (o.behind) continue;
        std::vector<Rect> next;
        for (const Rect &r : left) {
            const double u0 = std::max(r.u0, o.u0), u1 = std::min(r.u1, o.u1), v0 = std::max(r.v0, o.v0), v1 = std::min(r.v1, o.v1);
            if (u0 >= u1 || v0 >= v1) {
                next.push_back(r);
                continue;
            }
            cut = true;
            if (r.u0 < u0) next.push_back({r.u0, u0, r.v0, r.v1});
            if (u1 < r.u1) next.push_back({u1, r.u1, r.v0, r.v1});
            if (r.v0 < v0) next.push_back({u0, u1, r.v0, v0});
            if (v1 < r.v1) next.push_back({u0, u1, v1, r.v1});
        }
        left = std::move(next);
    }
    if (cut) left.push_back(keep);
    return left;
}

// Past which one edge of a panel W by H the point u, v is (sx or sy set, the other 0), within that edge's
// own length, and how far past it. Negative on the panel or off a corner.
inline double PastEdge(double W, double H, double u, double v, int *sx, int *sy) {
    const double ou = (u < 0 ? -u : u) - W / 2, ov = (v < 0 ? -v : v) - H / 2;
    if (ou > 0 && ov <= 0) return *sx = u < 0 ? -1 : 1, *sy = 0, ou;
    if (ov > 0 && ou <= 0) return *sx = 0, *sy = v < 0 ? -1 : 1, ov;
    return -1;
}

// Whether panel b's edge, `outB` (a unit vector in the room, away from b there), faces panel a's edge,
// `outA`, for a grab between the two that resizes both (vrresizeboth.cpp): each panel lies beyond the
// other's edge (`ab`, from a's centre to b's), and each edge runs the way the other does (little of each
// one's outward along the other's run, `alongA` and `alongB`: unit directions). Panels turned toward the
// head, an arc's, face each other however far round they are; comparing the two edges' directions refused
// them past 45 degrees. Either way round the same: a's top edge and a turned b's left edge never pair, nor
// do two edges that run across each other (b tipped back 80 degrees beside a: their runs 80 degrees apart).
inline bool Facing(const double outA[3], const double alongA[3], const double outB[3], const double alongB[3], const double ab[3]) {
    const auto dot = [](const double x[3], const double y[3]) { return x[0] * y[0] + x[1] * y[1] + x[2] * y[2]; };
    return dot(outA, ab) > 0 && dot(outB, ab) < 0 && std::fabs(dot(outB, alongA)) < 0.5 && std::fabs(dot(outA, alongB)) < 0.5 &&
           std::fabs(dot(alongA, alongB)) > 0.5;
}
}  // namespace bandclear
