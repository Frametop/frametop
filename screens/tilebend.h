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

// A tile's curve: the radius of its cylinder (0: flat), how far round it may bend (its radius grows
// to keep under it, as a curved screen's in the room does: SCREEN_CURVE_MAX_DEG), and the radius of the
// wall where it stands (0: the layout's own; the sides may have another, tilecurve.h).
struct Curve {
    double radius = 0;
    double maxDeg = kMaxDeg;
    double wallM = 0;
    double MaxHalf() const { return std::clamp(maxDeg, 1.0, kMaxDeg) * M_PI / 360; }
};

struct Bend {
    double radius = 0;   // as it's curved (Curve::radius, or more: maxDeg)
    double width = 0;    // along the curve
    double back = 0;     // its middle this far behind the flat tile's
};

// The flat tile `widthM` wide, its middle `distM` from the middle of the wall's circle where it stands, of radius
// `wallM`, curved (vrtiles.cpp: tilecurve::SeatOf's, the sides' circle for a tile at the side).
inline Bend Of(double widthM, double distM, double wallM, const Curve &c) {
    if (!(c.radius > 0) || !(widthM > 0) || !(distM > 0) || !(wallM > 0)) return {0, widthM, 0};
    const double turn = std::atan2(widthM / 2, distM), half = wallM * std::sin(turn);
    const double r = std::max(c.radius, half / std::sin(c.MaxHalf())), a = std::asin(std::min(1.0, half / r));
    return {r, 2 * r * a, wallM * std::cos(turn) + r * (1 - std::cos(a)) - distM};
}

// Of the other way: half the turn round the wall's circle (radians) of the tile that's `arcM` along its curve. A
// resize let go on a curved tile takes that much of the grid (vrtiles.cpp's TileResized); taken as flat, it came
// back about a third bigger each time, so it only grew (user, 2026-12-07: "I can only make them larger").
inline double HalfTurn(double arcM, double wallM, const Curve &c) {
    if (!(c.radius > 0) || !(arcM > 0) || !(wallM > 0)) return 0;
    const double a = std::min(arcM / (2 * c.radius), c.MaxHalf()), half = arcM / (2 * a) * std::sin(a);
    return std::asin(std::min(half / wallM, 1.0));
}

// The flat tile laid out `widthM` wide with its middle on a sphere of radius `sphereM`, on the wall where it stands.
// (On a wall of its own radius it's as long along it as on the sphere, so its turn is the less the flatter that is.)
struct OnWall { double wallM, turn, distM; };   // the wall's radius, half its turn round it, its middle's distance
inline OnWall Stand(double widthM, double sphereM, const Curve &c) {
    const double wallM = c.wallM > 0 ? c.wallM : sphereM;
    const double turn = std::min(std::atan2(widthM / 2, sphereM) * sphereM / wallM, 89 * M_PI / 180);
    return {wallM, turn, widthM / 2 / std::tan(turn)};
}

// How tall the tile shows, laid out flat `widthM` x `heightM` with its middle on a sphere of radius `sphereM`: its
// picture keeps its shape, so its height goes with its width along the curve, seen from the nearer of its middle
// and its edges. Laid out at its flat height, the rows over and under a wide one stood degrees off
// it (user, 2026-12-06: "the tiled apps have massive gaps from the main display on the rows").
inline double Height(double widthM, double heightM, double sphereM, const Curve &c) {
    if (!(c.radius > 0) || !(widthM > 0) || !(sphereM > 0)) return heightM;
    const OnWall o = Stand(widthM, sphereM, c);
    const Bend b = Of(widthM, o.distM, o.wallM, c);
    return heightM * b.width / widthM * o.wallM / std::min(o.wallM, o.distM + b.back);
}

// How much taller than Height it is at its left and right edges, nearer than its middle: in a row that leans over or
// under your eyes its corners reach as far round you as a flat tile's of that height (tiling.h's SpanFor; council,
// 2026-12-20: spanned at Height, wide neighbours up there ran 3 to 14 cm into each other at their top corners).
inline double Corners(double widthM, double sphereM, const Curve &c) {
    if (!(c.radius > 0) || !(widthM > 0) || !(sphereM > 0)) return 1;
    const OnWall o = Stand(widthM, sphereM, c);
    // (on a tighter wall it leans less, so there it's the sphere's turn that counts)
    const double turn = std::min(o.turn, std::atan2(widthM / 2, sphereM));
    return std::min(o.wallM, o.distM + Of(widthM, o.distM, o.wallM, c).back) / (o.wallM * std::cos(turn));
}

}  // namespace tilebend
