// The tiles' wall upright at any height (user, 2026-12-06: "when we move it up and down in the
// settings ... keep the displays looking flat and not curving around my head position ... I might
// want to have the center line of my main display be below my eye line, but I don't want it to be
// curved. I still want it to be perfectly horizontal with the floor").
//
// The layout (tiling.h) stands the tiles on a desk line round a sphere centred at your eyes' height,
// each panel facing that centre: a desk set lower (DASH_TILE_DESK_DEG) leaned every panel back, the
// centre display too. While the wall is where the settings put it (not at Steam's bar), the sphere's
// centre goes up or down with the desk instead (vrtiles.cpp lifts the group frame `upM`), and round it
// the desk is where the centre display's middle is level with the centre: the centre display stands
// upright and its row level, at any height. The desk line stays where the setting says, at the wall
// straight ahead: `Eyes::deskDeg` from your eyes, `Eyes::radius` away.
// Header only, no OpenVR (screens/tests/tilelift-test.cpp).
#pragma once

#include "tiling.h"

#include <cmath>

namespace tilelift {

struct Level {
    double deskDeg = 0;   // the desk line round the sphere's centre (tiling::Params::deskDeg)
    double upM = 0;       // the sphere's centre over your eyes
};

// The level wall for the wall and desk as set (`e`), the sphere's centre `backM` behind your eyes, and
// the centre display's middle `aboveDeg` over the desk line round that centre (CentreAbove).
inline Level For(const tiling::Eyes &e, double backM, double aboveDeg) {
    Level l;
    l.deskDeg = -aboveDeg;
    l.upM = e.radius * std::sin(tiling::Rad(e.deskDeg)) - (e.radius + backM) * std::sin(tiling::Rad(l.deskDeg));
    return l;
}

// The centre display's middle over the desk line in layout `l`, round the sphere's centre (0 without one).
inline double CentreAbove(const tiling::Layout &l, int centre) {
    for (const tiling::Placed &p : l.tiles)
        if (p.id == centre) return p.elDeg - l.deskDeg;
    return 0;
}

}  // namespace tilelift
