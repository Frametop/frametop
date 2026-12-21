// A dashboard tile curved: how wide it is round its curve, how far back its middle goes, and how tall
// it shows. vrtiles.cpp curves tiles through this, and tiling.h lays them out as tall as they show.
//
// User, 2026-11-23, for the centre display: "Neighbors should ideally be positioned so they won't be
// blocked by the curve since the curve should follow how the display would angle naturally if there
// were many displays in the row". And 2026-12-20, for the rest: "all of them should be able to be curved
// now that we can set our own custom curve radii per display" (the centre alone could until then, always
// round the wall's own radius).
//
// So a curved tile spans what it spans flat, seen from the wall's centre: its left and right edges stand
// on the wall, at the depth of its neighbours' corners, and its middle goes back from them, more the
// tighter its curve. Curved at the wall's own radius its middle is on the wall too, and it follows
// the wall all the way.
// Pure: screens/tests/tilebend-test.cpp.
#pragma once

#include <algorithm>
#include <cmath>

namespace tilebend {

constexpr double kMaxDeg = 160;   // a tile bends no farther round than this, edge to edge

// A tile's curve: the radius of its cylinder (0: flat), and how far round it may bend (its radius grows
// to keep under it, as a curved screen's in the room does: SCREEN_CURVE_MAX_DEG).
struct Curve {
    double radius = 0;
    double maxDeg = kMaxDeg;
    double MaxHalf() const { return std::clamp(maxDeg, 1.0, kMaxDeg) * M_PI / 360; }
};

struct Bend {
    double radius = 0;   // as it's curved (Curve::radius, or more: maxDeg)
    double width = 0;    // along the curve
    double back = 0;     // its middle this far behind the flat tile's
};

// The flat tile `widthM` wide, its middle `distM` from the wall's centre, on a wall of radius `wallM`, curved.
inline Bend Of(double widthM, double distM, double wallM, const Curve &c) {
    if (!(c.radius > 0) || !(widthM > 0) || !(distM > 0) || !(wallM > 0)) return {0, widthM, 0};
    const double turn = std::atan2(widthM / 2, distM), half = wallM * std::sin(turn);
    const double r = std::max(c.radius, half / std::sin(c.MaxHalf())), a = std::asin(std::min(1.0, half / r));
    return {r, 2 * r * a, wallM * std::cos(turn) + r * (1 - std::cos(a)) - distM};
}

// Of the other way: how wide the flat tile is that's `arcM` along its curve. A resize let go on a curved
// tile is that much on the grid (vrtiles.cpp's TileResized); taken as flat, it came back about a third
// bigger each time, so it only grew (user, 2026-12-07: "I can only make them larger").
inline double FlatWidth(double arcM, double distM, double wallM, const Curve &c) {
    if (!(c.radius > 0) || !(arcM > 0) || !(distM > 0) || !(wallM > 0)) return arcM;
    const double a = std::min(arcM / (2 * c.radius), c.MaxHalf()), half = arcM / (2 * a) * std::sin(a);
    return 2 * distM * std::tan(std::asin(std::min(half / wallM, std::sin(kMaxDeg * M_PI / 360))));
}

// How tall the tile shows, laid out flat `widthM` x `heightM` with its middle on the wall: its picture
// keeps its shape, so its height goes with its width along the curve, seen from the nearer of its middle
// and its edges. Laid out at its flat height, the rows over and under a wide one stood degrees off
// it (user, 2026-12-06: "the tiled apps have massive gaps from the main display on the rows").
inline double Height(double widthM, double heightM, double wallM, const Curve &c) {
    const Bend b = Of(widthM, wallM, wallM, c);
    return b.radius > 0 ? heightM * b.width / widthM * wallM / std::min(wallM, wallM + b.back) : heightM;
}

}  // namespace tilebend
