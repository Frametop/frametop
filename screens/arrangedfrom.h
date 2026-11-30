// Where the screens were last arranged from (user, 2026-11-29: "Let's have the displays be relative to head
// position at reset position and not require a steamvr room because that is currently fairly unreliable from
// steamos"): your head, level, as it was when the screens were last arranged round you. A reset sets it as it
// moves the panels (vrrecentre.cpp: one command, so no universe change comes between the two); ft-layout tells
// it (`arrangedfrom X Y Z YAW`) in its apply, next to the first panel it places round that head, and at a
// save with nothing arranged yet, as it reads the head. ft-layout saves an arrangement relative to it, not to where your head is as you press
// Save, and not only in a room: a profile holds the screens as they sit round the reset position, in a
// temporary universe as well.
//   That works because it is kept as a place of the room, and goes where the room's panels go when their
// coordinates change under them: by standing's jump when SteamVR leaves the temporary universe it was told
// in (universefix.h's rule for a panel), and with a shared room's shift (roomshift.h). So the panels are
// round it as they were arranged, whatever SteamVR has done to its coordinates since. What you do to the
// panels doesn't move it: a drag, or Move All Windows (every panel dragged at once), is part of the
// arrangement a save takes, relative to where you were at the reset.
//   M is any type with a float m[3][4] (vr::HmdMatrix34_t in vrarrangedfrom.cpp). Header only, no OpenVR, so
// its test runs anywhere (screens/tests/arrangedfrom-test.cpp).
#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>

#include "posemath.h"
#include "recentre.h"
#include "universefix.h"

namespace arrangedfrom {

template <class M>
struct Frame {
    bool known = false;      // set since ft-screens started (a reset), or told (ft-layout)
    M at{};                  // level: where your head was, and the way it faced
    uint64_t universe = 0;   // the one SteamVR had then (0: it couldn't be read)
};

// As ft-screens' "head" says a pose: metres, and the yaw in degrees (left positive, 0 facing -Z).
template <class M>
Frame<M> Told(double x, double y, double z, double yawDeg, uint64_t universe) {
    return {true, recentre::Level<M>(x, y, z, yawDeg * M_PI / 180), universe};
}
// Your head now, in `universe`: a reset.
template <class M>
Frame<M> At(const M &head, uint64_t universe) { return {true, recentre::LevelHead(head), universe}; }
template <class M>
double YawDeg(const Frame<M> &f) { return recentre::YawOf(f.at) * 180 / M_PI; }

// The room's coordinates moved by `step` (a shift, a universe's jump: both level). It is made level again
// from its place and its yaw each time, so a long row of small steps doesn't wear it.
template <class M>
void Step(Frame<M> &f, const M &step) {
    if (f.known) f.at = recentre::LevelHead(posemath::Mul(step, f.at));
}

// A universe change, as a panel placed in `f.universe` takes it: moved by standing's jump when that one was
// temporary and is the one left, and of the new one from then on. Whether it moved.
template <class M>
bool Follow(Frame<M> &f, const universefix::Switch &sw, universefix::Kind from) {
    if (!f.known || !universefix::Follows(f.universe, sw, from)) return false;
    if (sw.moved) {
        M jump;
        std::memcpy(jump.m, sw.jump.m, sizeof jump.m);
        Step(f, jump);
    }
    f.universe = sw.to;
    return sw.moved;
}

}  // namespace arrangedfrom
