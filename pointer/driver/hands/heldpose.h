// A hand held as a game's controller: where the Frame controller goes so a game's gun, sword or own
// hand follows the wrist and points where the fist points, trimmed by the wearer. Plain math with no
// OpenVR, so pointer/tests/handskeleton-test.cpp checks it offline.
//
// The hand's frame (HeldFrame): at the palm's centre, -Z from the wrist through the middle knuckle
// (where a fist points: the metacarpals, whatever the fingers do), +X normal to the palm toward the
// hand's right, +Y toward the thumb. The controller is placed so its tip (aim) pose turns that way and
// its OpenXR grip pose sits at the palm. Until 2026-12-07 the grip pose took the frame's turn too, and
// the aim, 43 degrees below the grip on a Frame controller, pointed that far down (user: "our hands are
// now pointed down too much").
//
// The trim (PoseTrim, frametop.conf's HANDS_GAME_TILT, HANDS_GAME_TURN, HANDS_GAME_ROLL, degrees; the
// Hands page's pose guide shows it): tilt up, turn inward (toward the other hand), roll the top
// outward. Mirrored for the left hand, so one setting suits both.
#pragma once

#include "skeleton.h"

namespace fthand {

// The Frame controller's OpenXR grip pose relative to its raw pose (frame_controller_{left,right}.json,
// component "openxr_grip": origin, rotate_xyz 2.8091 0 0; the same on both sides).
inline Pose GripOffset() { return {{0.003117, -0.004277, 0.099501}, AxisAngle({1, 0, 0}, 2.8091)}; }

// The hand's frame in the head frame (see the top).
inline Pose HeldFrame(const HandJoints &h) {
    const Vec3 wrist = h.joint[0].p, middle = h.joint[9].p;
    const Vec3 fwd = md::Normalize(middle - wrist);
    Vec3 back = Rotate(h.joint[0].q, {0, 1, 0});            // out of the back of the hand
    back = md::Normalize(back - fwd * md::Dot(back, fwd));
    const Vec3 x = h.right ? back : back * -1.0;
    const Vec3 at = (wrist + middle) * 0.5 - back * 0.015;   // the palm's surface
    const Vec3 z = fwd * -1.0;
    return {at, FromBasis({x, md::Cross(z, x), z})};
}

struct PoseTrim {
    double tilt = 0, turn = 0, roll = 0;   // degrees: up, inward, the top outward
};

inline Quat TrimTurn(const PoseTrim &t, bool right) {
    const double s = right ? 1 : -1;
    return AxisAngle({0, 1, 0}, s * t.turn) * AxisAngle({1, 0, 0}, t.tilt) * AxisAngle({0, 0, 1}, -s * t.roll);
}

// The controller's aim (tip) pose for a hand frame in the room (HeldFrame, filtered), trimmed: its aim
// turned as the frame is, its grip pose at the frame's origin.
inline Pose HeldAim(const Pose &frame, const PoseTrim &trim, bool right) {
    const Pose tip = TipOffset(right);
    Pose raw;
    raw.q = Normalized(frame.q * TrimTurn(trim, right) * Conj(tip.q));
    raw.p = frame.p - Rotate(raw.q, GripOffset().p);
    return raw * tip;
}

}  // namespace fthand
