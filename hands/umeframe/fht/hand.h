// Hand state shared by every backend and output. Joint order and axes follow OpenXR XR_EXT_hand_tracking:
// for each joint, -Z points along the bone towards the fingertip and +Y points out of the back of the hand.
#pragma once
#include <array>
#include <cstdint>

#include "fht/math.h"

namespace fht {

enum class Joint : int {
    Palm = 0,
    Wrist,
    ThumbMetacarpal, ThumbProximal, ThumbDistal, ThumbTip,
    IndexMetacarpal, IndexProximal, IndexIntermediate, IndexDistal, IndexTip,
    MiddleMetacarpal, MiddleProximal, MiddleIntermediate, MiddleDistal, MiddleTip,
    RingMetacarpal, RingProximal, RingIntermediate, RingDistal, RingTip,
    LittleMetacarpal, LittleProximal, LittleIntermediate, LittleDistal, LittleTip,
    Count
};
constexpr int kJointCount = static_cast<int>(Joint::Count);  // 26

enum class Side : int { Left = 0, Right = 1 };

struct JointPose {
    Pose pose;
    float radius = 0.01f;  // meters
};

struct HandState {
    Side side = Side::Left;
    bool tracked = false;      // false = no hand this frame (or confidence too low)
    float confidence = 0.0f;   // 0-1, from the backend
    int64_t timestamp_ns = 0;  // camera exposure time, CLOCK_MONOTONIC
    int gesture = 0;           // a microgesture that happened this frame (Meta's MicrogestureType 1-9), 0 = none
    bool gesture_model = false;  // Meta's microgesture model is running for this hand (gesture can be PinchStart)
    int views = 0;             // camera views used for this hand this frame (1 or 2)
    float sigma = 0.0f;        // mean landmark uncertainty (m)
    std::array<JointPose, kJointCount> joints{};  // in the HMD (head) frame unless stated otherwise

    const Vec3& pos(Joint j) const { return joints[static_cast<int>(j)].pose.position; }
    const Quat& rot(Joint j) const { return joints[static_cast<int>(j)].pose.orientation; }
};

}  // namespace fht
