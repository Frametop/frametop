// Where the gamepad pill goes over its panel's top edge (vrgamepad.cpp): centred, or beside a grab bar
// that is there already. A panel tiled above hangs its bar in the gap between the two, just where the pill
// goes, and a panel's own bar can be on its top edge: the two took the laser from each other many times a
// second (user, 2026-12-10). Beside it, both can be clicked.
// Pure geometry: no OpenVR (screens/tests/padpill-test.cpp). On the panel's surface: u right, v up, metres.
#pragma once

#include "barside.h"

#include <cmath>
#include <vector>

namespace padpill {

// How much nearer the head than its panel's surface it is, as a share of the way there: in front of every
// bar and resize edge round it, the ones of a panel above that's tilted toward you too. The nearest overlay
// is the one that gets the laser.
constexpr double kNear = 0.04;

// The u of its middle: 0, or the nearest to it where a pill `half` wide each way, from v0 to v1, is `gap`
// clear of every bar.
inline double Along(double half, double v0, double v1, double gap, const std::vector<barside::Box> &bars) {
    const auto clear = [&](double u) {
        for (const barside::Box &b : bars)
            if (v1 + gap > b.v0 && v0 - gap < b.v1 && u + half + gap > b.u0 + 1e-9 && u - half - gap < b.u1 - 1e-9) return false;
        return true;
    };
    if (clear(0)) return 0;
    double best = 1e9;
    for (const barside::Box &b : bars)
        for (const double u : {b.u1 + gap + half, b.u0 - gap - half})
            if (std::fabs(u) < std::fabs(best) - 1e-9 && clear(u)) best = u;
    return best < 1e9 ? best : 0;
}

}  // namespace padpill
