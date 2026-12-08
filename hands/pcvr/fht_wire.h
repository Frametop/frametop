// Steam Link PCVR hand streaming wire protocol and conversion from Frametop's fh_hands/fh_gestures
// rings to UmeFrame's driver_fht UDP format (MIT, github.com/Minty245/UmeFrame, fht/protocol.h).
//
// Header only and free of OpenVR so hands/pcvr/pcvr-test.cpp checks the layout, joint mapping,
// room-space placement, gesture bits, beacon parsing, and gating offline under ASAN/UBSAN.
#pragma once

#include "../../pointer/driver/hands/pose.h"
#include "../../pointer/driver/hands/skeleton.h"
#include "../include/fh_gestures.h"
#include "../include/fh_hands.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace ftpcvr {

// Wire layout compatible with UmeFrame's driver_fht.dll (v1.0.2+, protocol version 2).
namespace wire {

constexpr uint32_t kMagic = 0x31544846u;      // "FHT1"
constexpr uint16_t kVersion = 2;
constexpr uint16_t kDefaultPort = 27870;
constexpr uint32_t kHeadMagic = 0x48544846u;  // "FHTH"
constexpr uint16_t kDefaultHeadPort = 27871;
constexpr uint32_t kHelloMagic = 0x50544846u; // "FHTP"

enum Buttons : uint8_t {
    kIndexPinch = 1u << 0,
    kMiddlePinch = 1u << 1,
    kRingPinch = 1u << 2,
    kPinkyPinch = 1u << 3,
    kSystem = 1u << 4,
    kDashboardArmed = 1u << 5,
    kGrip = 1u << 6,
    kPassthrough = 1u << 7,
};

enum PacketFlags : uint32_t {
    kRoomSpace = 1u << 0,
    kAhead = 1u << 2,
    kPcStreaming = 1u << 3,
};

enum HandFlags : uint8_t {
    kControllerHeld = 1u << 0,
    kPcHasController = 1u << 1,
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
    uint8_t tracked;
    uint8_t side;      // 0 left, 1 right
    uint8_t buttons;
    uint8_t flags;
    float confidence;
    float pinch[4];    // index, middle, ring, pinky
    float grip;
    Pose aim;
    Joint joints[26];  // OpenXR XR_EXT_hand_tracking order
    uint8_t gestures;
};

struct Packet {
    uint32_t magic;
    uint16_t version;
    uint16_t size;
    uint32_t sequence;
    uint32_t flags;
    int64_t timestamp_ns;
    Hand hands[2];     // [0] left, [1] right
};
#pragma pack(pop)

struct HeadPose {
    uint32_t magic;
    uint16_t version;
    uint16_t size;
    int64_t timestamp_ns;
    Pose pose;
    uint8_t valid;
    uint8_t controller_held;
    uint8_t controller_pos_valid;
    uint8_t pc_controllers;
    float controller_pos[2][3];
};
constexpr size_t kHeadPoseV1Size = 48;

struct Hello {
    uint32_t magic;
    uint16_t version;
    uint16_t size;
};

static_assert(sizeof(Pose) == 28, "wire::Pose layout");
static_assert(sizeof(Joint) == 32, "wire::Joint layout");
static_assert(sizeof(Hand) == 4 + 4 + 16 + 4 + 28 + 26 * 32 + 1, "wire::Hand layout");
static_assert(sizeof(Packet) == 24 + 2 * sizeof(Hand), "wire::Packet layout");
static_assert(sizeof(Hello) == 8, "wire::Hello layout");
static_assert(offsetof(HeadPose, controller_pos) == kHeadPoseV1Size && sizeof(HeadPose) == kHeadPoseV1Size + 24,
              "wire::HeadPose layout");

}  // namespace wire

// Only stream to the PC when explicitly enabled, Steam Link is the active VR scene app (or
// --always was requested), and a PC destination IP is known.
inline bool ShouldStream(bool enabled, bool steam_link_active, bool pc_available) {
    return enabled && steam_link_active && pc_available;
}

struct BeaconInfo {
    bool recognized = false;
    bool is_head_pose = false;     // true for live FHTH HeadPose, false for FHTP Hello
    uint8_t pc_controllers = 0;    // valid only when is_head_pose is true (bit 0 left, bit 1 right)
};

// Parse an incoming UDP packet on the discovery/head-pose port (default 27871) from a PC running
// driver_fht. Announcements (FHTP) discover the PC's IP without reporting controller presence;
// live HeadPose packets (FHTH) carry the PC's current Steam Link controller mask.
inline BeaconInfo ParseBeacon(const void *buf, size_t len) {
    BeaconInfo out;
    if (!buf || len < sizeof(wire::Hello)) return out;
    uint32_t magic = 0;
    std::memcpy(&magic, buf, sizeof magic);
    if (magic == wire::kHelloMagic) {
        wire::Hello h{};
        std::memcpy(&h, buf, sizeof h);
        if (h.version >= 1 && h.size >= sizeof(wire::Hello) && len >= h.size) out.recognized = true;
        return out;
    }
    if (magic == wire::kHeadMagic && len >= wire::kHeadPoseV1Size) {
        wire::HeadPose hp{};
        std::memcpy(&hp, buf, std::min(len, sizeof hp));
        if (hp.version >= 1 && hp.size >= wire::kHeadPoseV1Size && len >= hp.size) {
            out.recognized = true;
            out.is_head_pose = true;
            out.pc_controllers = hp.pc_controllers & 3u;
        }
    }
    return out;
}

// A PC found by its beacons gets the hand and head poses, so it has to be one on this network: a
// private (RFC 1918) or link-local IPv4 address, host byte order. A PC anywhere else (a VPN's
// address, say) is named with HANDS_PCVR_HOST.
inline bool LocalAddress(uint32_t ip) {
    return (ip >> 24) == 10 || (ip >> 20) == 0xAC1 || (ip >> 16) == 0xC0A8 || (ip >> 16) == 0xA9FE;
}

// The PC the beacons name. While its beacons keep coming it keeps the stream: another machine's
// beacons don't take the poses over. With a PC named (HANDS_PCVR_HOST), only its beacons count.
struct Discovery {
    static constexpr uint64_t kFreshNs = 5'000'000'000ull;       // a PC is there this long after a beacon
    static constexpr uint64_t kControllersNs = 2'000'000'000ull; // and its controllers after a head pose
    uint32_t ip = 0;           // host byte order; 0: none yet
    uint64_t seen_ns = 0, pose_ns = 0;
    uint8_t controllers = 0;   // the PC's own controllers (bit 0 left, bit 1 right), from its last head pose

    bool Fresh(uint64_t now_ns) const { return ip != 0 && now_ns - seen_ns < kFreshNs; }
    // The address to send to (0: none): a PC found, while its beacons are fresh.
    uint32_t Target(uint64_t now_ns) const { return Fresh(now_ns) ? ip : 0; }
    uint8_t Controllers(uint64_t now_ns) const {
        return pose_ns != 0 && now_ns - pose_ns < kControllersNs ? controllers : 0;
    }
    // A beacon from `from` (host byte order). `named`: HANDS_PCVR_HOST's address, 0 for auto.
    // Returns whether it was taken.
    bool Take(uint32_t from, uint32_t named, const BeaconInfo &b, uint64_t now_ns) {
        if (!b.recognized || from == 0) return false;
        if (named ? from != named : !LocalAddress(from)) return false;
        if (from != ip) {
            if (Fresh(now_ns) && !named) return false;   // the PC in use is still there
            ip = from, pose_ns = 0, controllers = 0;
        }
        seen_ns = now_ns;
        if (b.is_head_pose) pose_ns = now_ns, controllers = b.pc_controllers;
        return true;
    }
};

namespace detail {

inline wire::Pose PackPose(const fthand::Pose &p) {
    return {float(p.p.x), float(p.p.y), float(p.p.z),
            float(p.q.w), float(p.q.x), float(p.q.y), float(p.q.z)};
}

inline fthand::Pose FromJoint(const fh_joint_t &j) {
    return {{j.p[0], j.p[1], j.p[2]}, fthand::Normalized({j.q[3], j.q[0], j.q[1], j.q[2]})};
}

inline float Clamp01(double v) { return float(std::clamp(v, 0.0, 1.0)); }

inline float PinchStrength(double dist_m) {
    // 0 at >= 6 cm, 1 at <= 1.5 cm.
    return Clamp01((0.06 - dist_m) / (0.06 - 0.015));
}

}  // namespace detail

// Convert Frametop's fh_hands_v3_t (or v2 zero-padded) + optional fh_gestures_t into one
// fht::wire::Packet ready to send to a PC running UmeFrame's driver_fht.dll.
// If the producer embedded a Standing capture-time head pose (FH_HEAD_VALID), it is preferred;
// otherwise `fallback_head` is used when `fallback_head_valid` is true.
inline wire::Packet BuildPacket(const fh_hands_v3_t &hands, size_t hands_bytes, const fh_gestures_t *gestures,
                                const fthand::Pose *fallback_head, bool fallback_head_valid, uint8_t held_mask,
                                uint8_t pc_ctl_mask, uint32_t seq, uint64_t now_ns) {
    wire::Packet p{};
    p.magic = wire::kMagic;
    p.version = wire::kVersion;
    p.size = static_cast<uint16_t>(sizeof(wire::Packet));
    p.sequence = seq;
    p.flags = wire::kPcStreaming;
    p.timestamp_ns = static_cast<int64_t>(hands.v1.capture_ns ? hands.v1.capture_ns : now_ns);
    p.hands[0].side = 0;
    p.hands[1].side = 1;

    fthand::Pose head{};
    bool room_space = false;
    if (hands_bytes >= sizeof(fh_hands_v3_t) && hands.v1.version >= 3 &&
        (hands.src.head_flags & FH_HEAD_VALID) && hands.src.head_space == FH_SPACE_STANDING) {
        head.p = {hands.src.head_p[0], hands.src.head_p[1], hands.src.head_p[2]};
        head.q = fthand::Normalized({hands.src.head_q[3], hands.src.head_q[0], hands.src.head_q[1], hands.src.head_q[2]});
        room_space = true;
    } else if (fallback_head && fallback_head_valid) {
        head = *fallback_head;
        room_space = true;
    }
    if (room_space) p.flags |= wire::kRoomSpace;

    for (int s = 0; s < 2; ++s) {
        if (held_mask & (1u << s)) p.hands[s].flags |= wire::kControllerHeld;
        if (pc_ctl_mask & (1u << s)) p.hands[s].flags |= wire::kPcHasController;
    }

    const bool has_fits = hands_bytes >= sizeof(fh_hands_v2_t) && hands.v1.version >= 2;
    const uint32_t n = std::min<uint32_t>(hands.v1.nhands, FH_HANDS_MAX_HANDS);
    for (uint32_t i = 0; i < n; ++i) {
        const fh_hand_t &h = hands.v1.hands[i];
        if (!has_fits) continue;
        const fh_hand_fit_t &fit = hands.fits[i];
        if (!(fit.flags & FH_FIT_VALID)) continue;
        const int side = (h.flags & FH_HAND_RIGHT) ? 1 : 0;
        wire::Hand &out = p.hands[side];
        if (out.tracked) continue;  // keep first fit per side

        fthand::HandJoints hj;
        hj.right = side == 1;
        for (int j = 0; j < 21; ++j) hj.joint[j] = detail::FromJoint(fit.joints[j]);

        // Map Frametop's 21 OpenXR joints to OpenXR XR_EXT_hand_tracking's 26 joints:
        //   0 Palm, 1 Wrist, 2..5 Thumb (CMC..Tip),
        //   6..10 Index (Meta..Tip), 11..15 Middle, 16..20 Ring, 21..25 Little.
        fthand::Pose xr[26];
        float rad[26];
        auto r_of = [&](int j) { return fit.joints[j].radius > 0.f ? fit.joints[j].radius : 0.008f; };
        xr[0] = {(hj.joint[0].p + hj.joint[9].p) * 0.5, hj.joint[0].q};
        rad[0] = std::max(r_of(0), 0.025f);
        xr[1] = hj.joint[0];
        rad[1] = std::max(r_of(0), 0.022f);
        for (int k = 0; k < 4; ++k) {
            xr[2 + k] = hj.joint[1 + k];
            rad[2 + k] = r_of(1 + k);
        }
        const fthand::Vec3 back_up = fthand::Rotate(hj.joint[0].q, {0, 1, 0});
        for (int f = 0; f < 4; ++f) {
            const int dst = 6 + 5 * f;
            const int src = 5 + 4 * f;
            const fthand::Vec3 meta_p = hj.joint[0].p + (hj.joint[src].p - hj.joint[0].p) * 0.2;
            xr[dst] = {meta_p, fthand::skel::Aimed(meta_p, hj.joint[src].p, back_up)};
            rad[dst] = std::max(r_of(src), 0.012f);
            for (int k = 0; k < 4; ++k) {
                xr[dst + 1 + k] = hj.joint[src + k];
                rad[dst + 1 + k] = r_of(src + k);
            }
        }

        const fthand::Pose aim_head = fthand::HandAim(hj);
        out.tracked = 1;
        out.side = static_cast<uint8_t>(side);
        out.confidence = detail::Clamp01(h.confidence > 0.f ? h.confidence : 1.0f);
        out.aim = detail::PackPose(room_space ? head * aim_head : aim_head);
        for (int j = 0; j < 26; ++j) {
            out.joints[j].pose = detail::PackPose(room_space ? head * xr[j] : xr[j]);
            out.joints[j].radius = rad[j];
        }

        // Gestures: prefer ft-hands' own hysteresis for index/middle pinch and grip when present,
        // and derive ring/pinky pinches directly from thumb-to-fingertip distance.
        const fthand::Vec3 thumb_tip = hj.joint[4].p;
        const double d_index = md::Length(thumb_tip - hj.joint[8].p);
        const double d_middle = md::Length(thumb_tip - hj.joint[12].p);
        const double d_ring = md::Length(thumb_tip - hj.joint[16].p);
        const double d_pinky = md::Length(thumb_tip - hj.joint[20].p);
        out.pinch[0] = detail::PinchStrength(d_index);
        out.pinch[1] = detail::PinchStrength(d_middle);
        out.pinch[2] = detail::PinchStrength(d_ring);
        out.pinch[3] = detail::PinchStrength(d_pinky);
        if (d_ring < 0.022) out.buttons |= wire::kRingPinch;
        if (d_pinky < 0.022) out.buttons |= wire::kPinkyPinch;

        if (gestures && gestures->version >= 1) {
            const fh_pinch_t &p1 = gestures->pinch[side];
            if (p1.flags & FH_PINCH_TRACKED) {
                out.pinch[0] = detail::Clamp01(p1.strength);
                if (p1.flags & FH_PINCH_DOWN) out.buttons |= wire::kIndexPinch;
            }
            if (gestures->version >= 2) {
                const fh_pinch_t &gr = gestures->grip[side];
                if (gr.flags & FH_PINCH_TRACKED) {
                    out.grip = detail::Clamp01(gr.strength);
                    if (gr.flags & FH_PINCH_DOWN) out.buttons |= wire::kGrip;
                }
            }
            if (gestures->version >= 3) {
                const fh_pinch_t &p2 = gestures->pinch2[side];
                if (p2.flags & FH_PINCH_TRACKED) {
                    out.pinch[1] = detail::Clamp01(p2.strength);
                    if (p2.flags & FH_PINCH_DOWN) out.buttons |= wire::kMiddlePinch;
                }
            }
        } else {
            if (d_index < 0.022) out.buttons |= wire::kIndexPinch;
            if (d_middle < 0.022) out.buttons |= wire::kMiddlePinch;
        }
    }
    return p;
}

}  // namespace ftpcvr
