// Where the screens were last arranged from (arrangedfrom.h), kept for ft-layout, which saves an arrangement
// relative to it:
//   arrangedfrom X Y Z YAW -> "ok X Y Z YAW"   told: your head then, as "head" says a pose
//   arrangedfrom           -> "ok X Y Z YAW"   where that is in the room now; an error before it's told
// It is told in the universe SteamVR has now, and vr.cpp carries it from there when the room's coordinates
// change under the panels: ArrangedFromFollows at a universe change, ArrangedFromShifted at a shared room's shift.
// Nothing you do to the panels moves it (a drag, Move All Windows): that's the arrangement a save takes.
#include "vrpanel.h"
#include "arrangedfrom.h"

#include <cstdio>

namespace ftvr {
namespace {
arrangedfrom::Frame<Mat> g_arrangedFrom;
}

void ArrangedFromCommand(const vrcmd::Cmd &c, char *reply, int size) {
    if (c.got) {
        if (!vrcmd::ArrangedFromOk(c)) return (void)std::snprintf(reply, size, "error arrangedfrom [<x> <y> <z> <degrees>]");
        g_arrangedFrom = arrangedfrom::Told<Mat>(c.x, c.y, c.z, c.yaw, UniverseNow());
        std::printf("the screens were arranged from %.2f %.2f %.2f, facing %.0f degrees (universe %llu)\n", c.x, c.y, c.z, c.yaw,
                    (unsigned long long)g_arrangedFrom.universe);
    }
    if (!g_arrangedFrom.known) return (void)std::snprintf(reply, size, "error not arranged yet");
    const Mat &at = g_arrangedFrom.at;
    std::snprintf(reply, size, "ok %.4f %.4f %.4f %.2f", at.m[0][3], at.m[1][3], at.m[2][3], arrangedfrom::YawDeg(g_arrangedFrom));
}

void ArrangedFromShifted(const Mat &by) { arrangedfrom::Step(g_arrangedFrom, by); }

void ArrangedFromFollows(const universefix::Switch &sw, universefix::Kind from) { arrangedfrom::Follow(g_arrangedFrom, sw, from); }

}  // namespace ftvr
