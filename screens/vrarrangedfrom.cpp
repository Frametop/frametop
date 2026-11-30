// Where the screens were last arranged from (arrangedfrom.h), kept for ft-layout, which saves an arrangement
// relative to it:
//   arrangedfrom X Y Z YAW -> "ok X Y Z YAW"   told: your head then, as "head" says a pose
//   arrangedfrom           -> "ok X Y Z YAW"   where that is in the room now; an error before it's known
// A reset sets it itself, as it moves the panels (ArrangedFromHead, vrrecentre.cpp). Either way it is of the
// universe SteamVR has then, and vr.cpp carries it from there when the room's coordinates change under the
// panels: ArrangedFromFollows at a universe change, ArrangedFromShifted at a shared room's shift. Nothing
// else you do to the panels moves it (a drag, Move All Windows): that's the arrangement a save takes.
#include "vrpanel.h"
#include "arrangedfrom.h"

#include <cstdio>

namespace ftvr {
namespace {
arrangedfrom::Frame<Mat> g_arrangedFrom;

void Say(const char *how) {
    const Mat &at = g_arrangedFrom.at;
    std::printf("the screens were arranged from %.2f %.2f %.2f, facing %.0f degrees (%s, universe %llu)\n", at.m[0][3], at.m[1][3],
                at.m[2][3], arrangedfrom::YawDeg(g_arrangedFrom), how, (unsigned long long)g_arrangedFrom.universe);
}
}  // namespace

void ArrangedFromCommand(const vrcmd::Cmd &c, char *reply, int size) {
    if (c.got) {
        if (!vrcmd::ArrangedFromOk(c)) {   // (no place to keep: whatever it was before, the screens aren't round that now)
            if (g_arrangedFrom.known) std::printf("told to keep no place a head can be: where the screens were arranged from is forgotten\n");
            g_arrangedFrom = {};
            return (void)std::snprintf(reply, size, "error arrangedfrom [<x> <y> <z> <degrees>]");
        }
        g_arrangedFrom = arrangedfrom::Told<Mat>(c.x, c.y, c.z, c.yaw, UniverseNow());
        Say("told");
    }
    if (!g_arrangedFrom.known) return (void)std::snprintf(reply, size, "error not arranged yet");
    const Mat &at = g_arrangedFrom.at;
    std::snprintf(reply, size, "ok %.4f %.4f %.4f %.2f", at.m[0][3], at.m[1][3], at.m[2][3], arrangedfrom::YawDeg(g_arrangedFrom));
}

void ArrangedFromHead(const Mat &head) {
    g_arrangedFrom = arrangedfrom::At(head, UniverseNow());
    Say("a reset");
}

void ArrangedFromShifted(const Mat &by) { arrangedfrom::Step(g_arrangedFrom, by); }

void ArrangedFromFollows(const universefix::Switch &sw, universefix::Kind from) {
    if (arrangedfrom::Follow(g_arrangedFrom, sw, from)) Say("moved with the room");
}

}  // namespace ftvr
