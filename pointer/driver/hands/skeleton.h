// A tracked hand as a Frame controller in that hand: where the controller is (its raw pose) and
// SteamVR's 31-bone hand skeleton relative to it. Plain math with no OpenVR, so
// pointer/tests/handskeleton-test.cpp checks it offline.
//
// In: ft-hands' fitted skeleton (hands/include/fh_hands.h, fh_hand_fit_t): 21 joints in the head
// frame, indexed like MediaPipe's landmarks, each with OpenXR's joint frame (-Z along the bone
// toward the fingertip, +Y out of the back of the hand), and the head's pose in the room.
//
// The controller: a Frame controller is aimed by its tip pose, which points about 40 degrees below
// its raw -Z (its render model's "tip" component). The bare hand aims where its fingers point, from
// the wrist through the index and middle knuckles, with the thumb's side up (a hand held like a
// karate chop holds a controller upright). That aim is put at the tip, and the raw pose is the tip
// pose with the Frame model's tip offset taken off. Games then find the grip, the aim and the hand
// model where a Frame controller held that way has them.
//
// SteamVR's skeleton (openvr.h HandSkeletonBone; the OpenVR wiki's driver API page, "Bone
// structure"): 0 root, 1 wrist, the thumb 2-5 (metacarpal, proximal, distal, tip), then per finger
// 5 bones from its metacarpal to its tip (index 6-10, middle 11-15, ring 16-20, little 21-25), and
// 26-30 aux bones, children of the root at each finger's last joint before the tip. Transforms are
// in their parent's space. Bone frames aren't OpenXR's: a right hand's bones run along -X and a
// left hand's along +X. The fixed turns between the two are Monado's (src/xrt/drivers/steamvr_lh
// device.cpp: right_hand_rotate, left_hand_rotate and the wrist's), applied the other way round.
// MediaPipe has no landmark at a finger's metacarpal joint (near the wrist), so it is put a fifth
// of the way from the wrist to the knuckle, aimed at the knuckle.
#pragma once

#include "pose.h"

namespace fthand {

constexpr int kBones = 31;

struct HandJoints {
    bool right = false;
    Pose joint[21];   // head frame, OpenXR joint frames (fh_joint_t: p, q as x y z w)
};

struct HandController {
    Pose raw;                 // the controller's raw pose in the room
    Pose aim;                 // the hand's aim (the tip pose), in the room
    Pose bones[kBones];       // SteamVR's skeleton, each bone in its parent's space
    Vec3 palm;                // the palm's centre in the room (for "a controller is in this hand")
};

// The Frame controller's tip pose relative to its raw pose (frame_controller_{left,right}.json,
// component "tip": origin, rotate_xyz -40 0 0).
inline Pose TipOffset(bool right) {
    return {{right ? -0.012694 : 0.012694, -0.02522, 0.020687}, AxisAngle({1, 0, 0}, -40)};
}

namespace skel {

// OpenXR joint frame = OpenVR bone frame * these (Monado's), so OpenVR = OpenXR * conj(these).
inline Quat FingerTurn(bool right) {
    const Quat ry = AxisAngle({0, 1, 0}, 90);
    return right ? ry : AxisAngle({0, 0, 1}, 180) * ry;
}
inline Quat WristTurn(bool right) {
    return right ? AxisAngle({0, 0, 1}, 90) * AxisAngle({0, 1, 0}, 180)
                 : AxisAngle({1, 0, 0}, 180) * AxisAngle({0, 0, 1}, -90);
}

// Each bone's parent.
constexpr int kParent[kBones] = {-1, 0, 1, 2, 3, 4, 1, 6, 7, 8, 9, 1, 11, 12, 13, 14, 1, 16, 17, 18, 19,
                                 1, 21, 22, 23, 24, 0, 0, 0, 0, 0};
// The bone each aux bone copies (in model space): each finger's last before the tip.
constexpr int kAuxOf[5] = {4, 9, 14, 19, 24};

// A frame whose -Z runs from `from` to `to`, with +Y as near `up` as that allows.
inline Quat Aimed(Vec3 from, Vec3 to, Vec3 up) {
    const Vec3 z = md::Normalize(from - to);
    const Vec3 x = md::Normalize(md::Cross(up, z));
    return FromBasis({x, md::Cross(z, x), z});
}

}  // namespace skel

// The hand's aim in the head frame: from the wrist through the index and middle knuckles' midpoint,
// +Y toward the thumb's side, at that midpoint.
inline Pose HandAim(const HandJoints &h) {
    const Vec3 knuckles = (h.joint[5].p + h.joint[9].p) * 0.5;
    const Vec3 thumbSide = h.joint[5].p - h.joint[17].p;   // little knuckle to index knuckle
    return {knuckles, skel::Aimed(h.joint[0].p, knuckles, thumbSide)};
}

// aim: the aim in the room to give it (rayaim.h); nullptr: the hand's own (HandAim).
// The Frame controller's OpenXR grip pose relative to its raw pose (frame_controller_{left,right}.json,
// component "openxr_grip": origin, rotate_xyz 2.8091 0 0; the same on both sides).
inline Pose GripOffset() { return {{0.003117, -0.004277, 0.099501}, AxisAngle({1, 0, 0}, 2.8091)}; }

// The hand's OpenXR grip pose in the head frame (the spec's, for a tracked hand): at the palm's centre
// on its surface, -Z where the straightened fingers point, +X normal to the palm toward the hand's
// right (out of the palm on the left hand, out of the back on the right), +Y toward the thumb. A game
// puts what the hand holds, and its own hand, at the grip pose: a controller placed so its grip lies
// here follows the wrist (user, 2026-12-06: "They don't seem to actually be following my wrists").
inline Pose HandGrip(const HandJoints &h) {
    const Vec3 wrist = h.joint[0].p, middle = h.joint[9].p;
    const Vec3 fwd = md::Normalize(middle - wrist);
    Vec3 back = Rotate(h.joint[0].q, {0, 1, 0});            // out of the back of the hand
    back = md::Normalize(back - fwd * md::Dot(back, fwd));
    const Vec3 x = h.right ? back : back * -1.0;
    const Vec3 at = (wrist + middle) * 0.5 - back * 0.015;   // the palm's surface
    const Vec3 z = fwd * -1.0;
    return {at, FromBasis({x, md::Cross(z, x), z})};
}

inline HandController ToController(const HandJoints &h, const Pose &head, const Pose *aim = nullptr) {
    HandController out;
    out.aim = aim ? *aim : head * HandAim(h);
    out.raw = out.aim * Inverse(TipOffset(h.right));
    out.palm = Apply(head, (h.joint[0].p + h.joint[9].p) * 0.5);

    // Every bone in model space (relative to the raw pose), in OpenVR's bone frames.
    const Pose toModel = Inverse(out.raw) * head;
    const Quat finger = Conj(skel::FingerTurn(h.right)), wrist = Conj(skel::WristTurn(h.right));
    auto model = [&](const Pose &j, const Quat &turn) {
        Pose m = toModel * j;
        m.q = Normalized(m.q * turn);
        return m;
    };
    Pose m[kBones];
    m[0] = Pose{};
    m[1] = model(h.joint[0], wrist);
    for (int i = 0; i < 4; ++i) m[2 + i] = model(h.joint[1 + i], finger);
    for (int f = 0; f < 4; ++f) {
        const int b = 6 + 5 * f, k = 5 + 4 * f;   // its first bone; its knuckle's landmark
        const Vec3 at = h.joint[0].p + (h.joint[k].p - h.joint[0].p) * 0.2;
        const Vec3 up = Rotate(h.joint[0].q, {0, 1, 0});   // the back of the hand
        m[b] = model({at, skel::Aimed(at, h.joint[k].p, up)}, finger);
        for (int i = 0; i < 4; ++i) m[b + 1 + i] = model(h.joint[k + i], finger);
    }
    for (int a = 0; a < 5; ++a) m[26 + a] = m[skel::kAuxOf[a]];

    for (int b = 0; b < kBones; ++b)
        out.bones[b] = skel::kParent[b] < 0 ? m[b] : Inverse(m[skel::kParent[b]]) * m[b];
    return out;
}

}  // namespace fthand
