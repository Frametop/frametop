// Debug skeleton view: what a SteamVR driver sends fht_handview (a small overlay app on the same machine) so it can
// draw, per hand, the tracked joints and the skeleton SteamVR is given, side by side in the room.
// Turned on with `debug_skeleton = 1` in the driver's driver.txt. Localhost UDP, one packet per hand per update.
#pragma once
#include <cstdint>

namespace fht::debugview {

constexpr uint16_t kPort = 27873;
constexpr uint32_t kMagic = 0x44544846;  // "FHTD"
constexpr uint32_t kVersion = 3;  // 2: bone and joint 'up' axes; 3: bone orientations
constexpr int kJoints = 26;  // OpenXR hand joints (fht/hand.h order)
constexpr int kBones = 31;   // SteamVR skeleton bones (src/output/steamvr_skeleton.h order)

#pragma pack(push, 1)
struct HandPacket {
    uint32_t magic = kMagic;
    uint32_t version = kVersion;
    uint8_t side = 0;   // 0 left, 1 right
    uint8_t valid = 0;  // 0: hand not tracked (hide it)
    uint8_t pad[2] = {0, 0};
    int64_t steady_ns = 0;  // sender's steady clock
    // All positions in meters, in the driver's tracking space (SteamVR's raw tracking space: identity
    // world-from-driver), at the moment shown to SteamVR.
    float joints[kJoints][3] = {};  // the tracker's joints after the driver's smoothing and interpolation
    float bones[kBones][3] = {};    // each SteamVR bone's position: device pose x the chained skeleton
    float device[7] = {};           // the device pose SteamVR gets (x y z, qw qx qy qz)
    // Which way each bone is turned (the glove meshes follow this, the dots can't show it): each SteamVR bone's
    // local +y axis, and each tracked joint's, in the same bone convention (unit vectors, tracking space).
    float bone_up[kBones][3] = {};
    float joint_up[kJoints][3] = {};
    // Each SteamVR bone's orientation in the same space (w x y z): with bones[], the skeleton exactly as games get it,
    // for hand models rigged to Valve's hand skeleton.
    float bone_rot[kBones][4] = {};
};
#pragma pack(pop)
static_assert(sizeof(HandPacket) == 4 + 4 + 4 + 8 + 2 * (kJoints * 12 + kBones * 12) + 28 + kBones * 16, "packet layout");

// The other way: fht_handview tells the driver what SteamVR shows (a driver can't ask), a few times a second and
// whenever it changes. The driver's device_pose = auto uses it: the laser's pose while the dashboard is open or no
// game runs, an Index controller's while a game does. Localhost only.
constexpr uint16_t kStatePort = 27874;
constexpr uint32_t kStateMagic = 0x53544846;  // "FHTS"
struct StatePacket {
    uint32_t magic = kStateMagic;
    uint32_t version = 1;
    uint8_t dashboard = 0;  // SteamVR's dashboard is open
    uint8_t game = 0;       // a scene app (a game) is running
    uint8_t pad[2] = {0, 0};
};
static_assert(sizeof(StatePacket) == 12, "state packet layout");

}  // namespace fht::debugview
