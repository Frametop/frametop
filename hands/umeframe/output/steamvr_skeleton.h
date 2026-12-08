// OpenXR 26-joint hand -> SteamVR 31-bone skeleton (parent-relative transforms).
// No OpenVR dependency so it can be unit tested anywhere.
//
// SteamVR bones: 0 root, 1 wrist, 2-5 thumb0-3, 6-10 index0-4, 11-15 middle0-4, 16-20 ring0-4,
// 21-25 pinky0-4, 26-30 aux (thumb, index, middle, ring, pinky). Bone 0 sits at the device pose; aux bones are
// children of the root and copy each finger's last knuckle.
//
// SteamVR's per-bone axes aren't documented; `SkeletonFix` is the constant change of frame from OpenXR joint
// frames to SteamVR bone frames (one for the wrist, one for finger and aux bones), per hand.
#pragma once
#include <array>

#include "fht/hand.h"

namespace fht {

constexpr int kSteamVRBoneCount = 31;

struct BoneTransform {
    Vec3 position;
    Quat orientation;
};

struct SkeletonFix {
    Quat wrist;   // applied to the wrist bone's frame
    Quat finger;  // applied to every finger and aux bone's frame
    // Use SteamVR's reference hand proportions (bone lengths, knuckle and thumb-base positions) with our tracked
    // rotations. Games' hand models are rigged to that skeleton; tracked lengths make their meshes misalign.
    bool reference_lengths = true;
    float reference_scale = 1.0f;  // reference proportions scaled to the user's hand (see steamvr_reference_scale)
    // Finger palm bones' twist about their length, as a share of Valve's rest twist (its palm arch): 1 = Valve's,
    // 0 = as tracked (flat). The palm-bone half of finger_twist_fit.
    float palm_roll = 0.0f;
    // Finger bones past the palm take Valve's rest twist about their length (0-1), directions unchanged.
    float finger_twist_fit = 0.0f;
    // Palm curve: how far the palm bones tilt towards the palm, 0 = as tracked (flat), 1 = Valve's rest hand, above 1
    // further. Spread and length stay as tracked. Index/middle and ring/little (outer) separately.
    float palm_shape = 0.0f, palm_shape_outer = 0.0f;
    // Keep each knuckle (the thumb's too) where it's tracked whatever the palm bone's tilt: the bone's wrist end moves instead
    // (inside the glove's wrist ring). Without it, palm_shape's tilt (which stops the glove's palm plates clipping)
    // also pulled the fingers towards the palm (Minty, 2026-11-26).
    // 0-1: 1 = knuckles where tracked, 0 = on Valve's curve (palm bones from Valve's bases), between = partway.
    float palm_keep_knuckles = 1.0f;
    // Slide the finished hand so one point matches the tracked hand (no turning).
    enum class Anchor { None, IndexTip, Pinch, Fingertips } anchor = Anchor::None;
    // Turn the wrist bone (0-1 of the way) so the palm bones sit against it as in Valve's rest hand, every other
    // bone staying where it is in the room. Glove meshes hang their cuff and wrist-side plates off the wrist bone and
    // the upper-palm plates off the palm bones; the tracker's wrist frame turned against the palm differently from
    // Valve's makes the two meet at an angle and clip (Minty, 2026-11-26).
    float wrist_fit = 0.0f;  // also with tracked lengths
    // Each digit's palm bone's wrist end moved (mm): x back along the bone (towards the wrist), y up (towards the back
    // of the hand), z sideways towards the thumb side; knuckles and fingers stay put. Valve's proportions only.
    Vec3 palm_thumb_offset_mm{0, 0, 0}, palm_index_offset_mm{0, 0, 0}, palm_middle_offset_mm{0, 0, 0},
        palm_ring_offset_mm{0, 0, 0}, palm_little_offset_mm{0, 0, 0};
    mutable float wrist_fit_deg = 0;  // out: how far the wrist bone was turned on the last call (degrees)
    // Move the wrist bone (0-1 of the way) so the finger palm bones start, on average, where they do from Valve's wrist
    // bone; everything else stays where it is in the room (the glove's cuff moves against its palm plates).
    float wrist_fit_position = 0.5f;
    mutable float wrist_fit_mm = 0;  // out: how far the wrist bone was moved on the last call (mm)
    // The wrist bone turned by hand on top of the fits (degrees): x tilt (its fingers end towards the back of the hand),
    // y turn (towards the thumb), z roll (the back of the hand towards the thumb). Everything else stays put.
    Vec3 wrist_turn_deg{-5, -5, 20};  // Minty's, The Lab, 2026-11-26
    float finger_length = 1.0f;  // finger bones (past the knuckle, not the thumb) x this, on top of the hand scale
    // With reference lengths: how far to blend back towards the hand as tracked (0 = Valve's proportions, which games'
    // hand meshes are rigged to; 1 = your hand's real proportions and positions, as skeleton_lengths = tracked).
    // Lets games' hands sit closer to the real hand without the full stretch of tracked lengths.
    float tracked_blend = 0.0f;
};

// The user's hand size relative to SteamVR's reference hand (finger lengths); ~1.0 for an average adult hand.
float steamvr_reference_scale(const HandState& hand);

// SteamVR's conventions (from ALVR's conversion). Overridable in the PC driver's settings.
SkeletonFix default_skeleton_fix(Side side);

// `device_pose`: the tracked device's pose in the same (head) frame as the joints.
std::array<BoneTransform, kSteamVRBoneCount> to_steamvr_skeleton(const HandState& hand, const Pose& device_pose,
                                                                 const SkeletonFix& fix);

// SteamVR's hand (like OpenXR's) bends every bone about one fixed local axis, the thumb included. Trackers that aim
// every bone's "up" at the back of the hand get the fingers right but not the thumb, whose bending plane is turned
// towards the palm, so games bend its mesh the wrong way. This rebuilds the thumb's joint frames from the plane it
// actually bends in (-Z along each bone, +X = -(bend axis), as for the fingers). `state` remembers the axis (in the
// hand's frame) through moments when the thumb is straight; keep it when the hand is lost (same hand, same axis).
struct ThumbAxis {
    Vec3 local{1, 0, 0};
    bool have = false;
};
void thumb_frames_from_bend(HandState& hand, ThumbAxis& state);

// Where an Index controller held in this hand would be (its raw pose), from the tracked wrist: the wrist bone sits at
// Valve's reference offset from it (OpenGloves' Index emulation, MIT: glove_anim.glb's REF:wrist_r). Games built for
// Index controllers (Half-Life: Alyx) place their hand at the controller's pose plus Index's own hand offset, not
// from the skeleton. `offset_mm` / `turn_deg` nudge it in the controller's frame (x right, y up, z back; degrees about
// x, y, z).
Pose index_device_pose(const HandState& hand, const SkeletonFix& fix, Vec3 offset_mm = {0, 0, 0},
                       Vec3 turn_deg = {0, 0, 0});

// Rebuild bone poses in the device frame by chaining parents (for tests and debugging).
std::array<BoneTransform, kSteamVRBoneCount> chain_to_device_space(
    const std::array<BoneTransform, kSteamVRBoneCount>& local);

// Parent index of each SteamVR bone (-1 for the root).
int steamvr_bone_parent(int bone);

}  // namespace fht
