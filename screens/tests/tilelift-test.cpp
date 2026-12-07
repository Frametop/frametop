// The tiles' wall upright at any height (screens/tilelift.h): the centre display level, the desk line
// where the setting says, and a new height only moving the wall up or down.
#include "../tilelift.h"

#include <cmath>
#include <cstdio>
#include <vector>

static int failed = 0;
static void check(const char *what, bool ok) {
    failed += !ok;
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
}
static bool near(double a, double b, double eps = 1e-6) { return std::fabs(a - b) <= eps; }

// The level wall for a desk set `deskDeg` from your eyes, laid out as RetileDash does: once round the
// last layout's centre, then again for the place that gives it.
struct Wall {
    tiling::Layout l;
    tilelift::Level lift;
};
static Wall LevelAt(double deskDeg, const std::vector<tiling::Column> &cols, int centre) {
    const tiling::Eyes e{2.7, deskDeg, 0.8, 80};
    const double back = 2.0;
    tiling::Params p;
    tiling::FromEyes(e, back, &p);
    p.reserveDeg = 0;
    Wall w;
    w.l = tiling::Arrange(cols, p);
    for (int pass = 0; pass < 2; ++pass) {
        w.lift = tilelift::For(e, back, tilelift::CentreAbove(w.l, centre));
        p.deskDeg = w.lift.deskDeg;
        w.l = tiling::Arrange(cols, p);
    }
    return w;
}
static const tiling::Placed &Of(const tiling::Layout &l, int id) {
    for (const auto &t : l.tiles)
        if (t.id == id) return t;
    static const tiling::Placed none;
    return none;
}

int main() {
    // a centre display with one over it, a column each side
    std::vector<tiling::Column> cols(3);
    cols[0].tiles = {{0, 0.8, 0.5}};
    cols[1].tiles = {{1, 1.6, 0.9}, {2, 0.8, 0.45}};
    cols[2].tiles = {{3, 0.7, 0.45}};
    const int centre = 1;

    const Wall low = LevelAt(-25, cols, centre), high = LevelAt(5, cols, centre);
    const tiling::Placed &c = Of(low.l, centre);
    check("the centre display stands upright (its middle level with the sphere's centre)", near(c.elDeg, 0, 1e-6));
    double m[3][4];
    tiling::Pose(c.azDeg, c.elDeg, c.distM, m);
    check("...its up straight up", near(m[1][1], 1, 1e-9));
    const double r = 2.7, back = 2.0;
    check("the desk line where the setting says, at the wall straight ahead",
          near(low.lift.upM + (r + back) * std::sin(tiling::Rad(low.lift.deskDeg)), r * std::sin(tiling::Rad(-25)), 1e-9));
    check("...below your eyes for a low desk", low.lift.upM < 0);
    check("...above them for a high one", high.lift.upM > 0);

    // A new height moves the wall and doesn't bend it: every tile where it was round the sphere's centre.
    bool same = low.l.tiles.size() == high.l.tiles.size();
    for (const auto &t : low.l.tiles) {
        const tiling::Placed &u = Of(high.l, t.id);
        same = same && near(t.elDeg, u.elDeg) && near(t.azDeg, u.azDeg) && near(t.distM, u.distM);
    }
    check("a new height only lifts the wall", same);
    check("...by the desk line's move", near(high.lift.upM - low.lift.upM, r * (std::sin(tiling::Rad(5)) - std::sin(tiling::Rad(-25))), 1e-9));

    // No centre display: the desk round the eyes' height, the wall lifted to the setting's line.
    tiling::Layout none;
    const tilelift::Level l0 = tilelift::For({2.7, -12, 0.8, 80}, back, tilelift::CentreAbove(none, -1));
    check("with no centre the desk is level with the sphere's centre", near(l0.deskDeg, 0) && near(l0.upM, r * std::sin(tiling::Rad(-12))));

    std::printf(failed ? "%d failed\n" : "all passed\n", failed);
    return failed ? 1 : 0;
}
