// Whether the mouse's pointer was left behind, for the helper to bring it back in front of you
// (ft-pointer.cpp, mouseMove). Header-only and free of OpenVR: pointer/tests/strayed-test.cpp.
//
// The pointer is a direction from where the head was at the last recenter (the anchor). Walk to another
// seat and it stays where it was in the room, often behind you. It only came back once the mouse had
// rested POINTER_IDLE (30 s), and a keyboard with a touchpad, carried along, is brushed more often than
// that, so it never rested (reported 2026-12-31: "Change spots sometimes and lose the cursor").
//
// Both have to hold: the head is well away from the anchor, further than leaning or standing up takes it,
// and the pointer is out of sight. One you can still see stays put, and so does one you left to the side
// without moving. It's asked at the first move after a rest, so a stroke under way never jumps.
#pragma once

#include "../common/vec3.h"

#include <algorithm>
#include <cmath>

namespace strayed {

inline constexpr double kAwayM = 1.0;     // the head this far from the anchor
inline constexpr double kUnseenDeg = 45;  // the pointer this far from where the head faces
inline constexpr double kRestS = 1.0;     // the mouse rested this long

// eye: the head now, facing: the way it faces (a unit vector). anchor: where the pointer's direction starts,
// point: where the pointer is. restS: seconds since the mouse last moved it.
inline bool Is(md::Vec3 eye, md::Vec3 facing, md::Vec3 anchor, md::Vec3 point, double restS) {
    if (restS < kRestS || md::Length(eye - anchor) < kAwayM) return false;
    const md::Vec3 to = point - eye;
    const double far = md::Length(to);
    if (far < 1e-3) return false;
    return std::acos(std::clamp(md::Dot(to * (1 / far), facing), -1.0, 1.0)) * 180 / M_PI > kUnseenDeg;
}

}  // namespace strayed
