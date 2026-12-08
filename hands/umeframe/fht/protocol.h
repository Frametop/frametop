// Frame -> PC hand packet (UDP). Little-endian, packed. One packet carries both hands.
// Poses are in the HMD (head) frame (+X right, +Y up, -Z forward, meters) and the driver attaches them to the HMD's
// pose; or, with kRoomSpace set, already in the room, placed with the Frame's own head pose at capture time.
#pragma once
#include <cstddef>
#include <cstdint>

namespace fht::wire {

constexpr uint32_t kMagic = 0x31544846;  // "FHT1"
constexpr uint16_t kVersion = 2;  // 2: Hand.gestures
constexpr uint16_t kDefaultPort = 27870;

enum Buttons : uint8_t {
    kIndexPinch = 1 << 0,
    kMiddlePinch = 1 << 1,
    kRingPinch = 1 << 2,
    kPinkyPinch = 1 << 3,
    kSystem = 1 << 4,          // dashboard gesture fired (held for one packet run)
    kDashboardArmed = 1 << 5,  // palm facing the eyes: hide the laser, show a hint
    kGrip = 1 << 6,
    kPassthrough = 1 << 7,  // both index fingers pinched together (right hand's packet only): toggle passthrough
};

// Meta's microgestures, held for a moment (~150 ms) after each one so the driver can turn them into button presses
// and thumbstick flicks. Directions are already sorted out on the Frame (settings swipe_to_tip etc.).
enum Gestures : uint8_t {
    kThumbTap = 1 << 0,
    kSwipeUp = 1 << 1,
    kSwipeDown = 1 << 2,
    kSwipeLeft = 1 << 3,
    kSwipeRight = 1 << 4,
    kIndexPoint = 1 << 5,  // pointing: index straight, the other fingers curled (Steam Link's index_point)
};

enum PacketFlags : uint32_t {
    kRoomSpace = 1u << 0,  // joints and aim are in the room (tracking universe), placed with the Frame's head pose at
                           // capture; the driver uses them as they are (the PC shares the Frame's tracking space)
    // 1u << 1: unused (was "a PC is streaming", for an old Steam Link workaround)
    kPcStreaming = 1u << 3,  // the Frame is streaming to a PC running our driver (its head poses are arriving). The
                             // Frame's driver then keeps its hands out of a hand role until the PC has that side's
                             // controller (kPcHasController): Steam Link builds each PC controller once, from whatever
                             // holds the role on the Frame when it first looks, and refuses our hands.
    kAhead = 1u << 2,  // a look-ahead: the hands one camera frame after the packet with the same sequence, predicted
                       // by Meta's motion model (timestamp = that later moment). Sent right after the real packet;
                       // drivers blend towards it instead of waiting a frame (interp_lookahead).
};

enum HandFlags : uint8_t {
    kControllerHeld = 1 << 0,  // a controller is in this hand (seen by the Frame's driver): leave the side to it
    kPcHasController = 1 << 1,  // the PC has a controller for this hand (Steam Link's copy of the Frame's)
};

#pragma pack(push, 1)
struct Pose {
    float px, py, pz;
    float qw, qx, qy, qz;
};

struct Joint {
    Pose pose;
    float radius;
};

struct Hand {
    uint8_t tracked;   // 0/1
    uint8_t side;      // 0 left, 1 right
    uint8_t buttons;   // Buttons bits
    uint8_t flags;     // HandFlags bits (was reserved: 0 from older senders)
    float confidence;  // 0-1
    float pinch[4];    // index, middle, ring, pinky strength 0-1
    float grip;        // 0-1 (fist)
    Pose aim;          // laser pointer: position = origin, -Z = direction
    Joint joints[26];  // OpenXR XR_EXT_hand_tracking order
    uint8_t gestures;  // Gestures bits
};

struct Packet {
    uint32_t magic;
    uint16_t version;
    uint16_t size;          // sizeof(Packet), lets the receiver reject mismatches
    uint32_t sequence;
    uint32_t flags;         // PacketFlags (was reserved: 0 from older senders = head-relative poses)
    int64_t timestamp_ns;   // sender's CLOCK_MONOTONIC at capture (for latency stats only)
    Hand hands[2];          // [0] left, [1] right
};
#pragma pack(pop)

// Head pose, SteamVR driver on the Frame -> fht-trackerd (UDP, localhost), every RunFrame. Lets the tracker work in
// room space (tracking universe). timestamp_ns: CLOCK_MONOTONIC when the pose was read.
constexpr uint32_t kHeadMagic = 0x48544846;  // "FHTH"
constexpr uint16_t kDefaultHeadPort = 27871;
constexpr uint8_t kHeldLookShift = 2;  // HeadPose::controller_held: the "look for this hand" bits
struct HeadPose {
    uint32_t magic;
    uint16_t version;
    uint16_t size;
    int64_t timestamp_ns;
    Pose pose;          // world (tracking universe) from head
    uint8_t valid;
    uint8_t controller_held;  // bit 0 left, bit 1 right: the Frame's driver sees a controller in that hand;
                              // bit 2 left, bit 3 right: it's resting there, so look for that hand
    uint8_t controller_pos_valid;  // (version 2) bit 0 left, bit 1 right: controller_pos is set
    uint8_t pc_controllers;  // (was reserved, 0) from the PC's driver: bit 0 left, bit 1 right, it has a controller there
    float controller_pos[2][3];    // (version 2) the controllers' positions, world (tracking universe), meters
};
constexpr size_t kHeadPoseV1Size = 48;  // up to controller_pos: what older drivers send

// The PC's driver announces itself on the local network (broadcast to the head-pose port every 2 s), so fht-trackerd
// on the Frame finds the PC without an address in its config (pc_host = auto).
constexpr uint32_t kHelloMagic = 0x50544846;  // "FHTP"
struct Hello {
    uint32_t magic;
    uint16_t version;  // 1
    uint16_t size;
};

static_assert(sizeof(Joint) == 32, "wire layout");
static_assert(sizeof(Hello) == 8, "wire layout");
static_assert(offsetof(HeadPose, controller_pos) == kHeadPoseV1Size && sizeof(HeadPose) == kHeadPoseV1Size + 24, "wire layout");
static_assert(sizeof(Hand) == 4 + 4 + 16 + 4 + 28 + 26 * 32 + 1, "wire layout");

}  // namespace fht::wire
