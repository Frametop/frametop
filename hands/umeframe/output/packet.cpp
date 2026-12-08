#include "output/packet.h"

#include <cstring>

namespace fht {
namespace {

wire::Pose to_wire(const Pose& p) {
    return {p.position.x, p.position.y, p.position.z, p.orientation.w, p.orientation.x, p.orientation.y,
            p.orientation.z};
}

void fill(wire::Hand& w, const HandFrame& f, uint8_t side) {
    std::memset(&w, 0, sizeof(w));
    w.side = side;
    w.tracked = f.hand.tracked ? 1 : 0;
    if (!w.tracked) return;
    w.buttons = f.buttons;
    w.gestures = f.gestures;
    w.confidence = f.hand.confidence;
    for (int i = 0; i < 4; ++i) w.pinch[i] = f.pinch[i];
    w.grip = f.grip;
    w.aim = to_wire(f.aim);
    for (int j = 0; j < kJointCount; ++j) {
        w.joints[j].pose = to_wire(f.hand.joints[j].pose);
        w.joints[j].radius = f.hand.joints[j].radius;
    }
}

}  // namespace

wire::Packet make_packet(const HandFrame& left, const HandFrame& right, uint32_t sequence, int64_t timestamp_ns) {
    wire::Packet p;
    std::memset(&p, 0, sizeof(p));
    p.magic = wire::kMagic;
    p.version = wire::kVersion;
    p.size = static_cast<uint16_t>(sizeof(wire::Packet));
    p.sequence = sequence;
    p.timestamp_ns = timestamp_ns;
    fill(p.hands[0], left, 0);
    fill(p.hands[1], right, 1);
    return p;
}

bool read_packet(const void* data, int size, wire::Packet& out) {
    if (size != static_cast<int>(sizeof(wire::Packet))) return false;
    std::memcpy(&out, data, sizeof(out));
    return out.magic == wire::kMagic && out.version == wire::kVersion && out.size == sizeof(wire::Packet);
}

Pose to_pose(const wire::Pose& p) { return {{p.px, p.py, p.pz}, {p.qw, p.qx, p.qy, p.qz}}; }

HandState to_hand_state(const wire::Hand& w) {
    HandState h;
    h.side = w.side ? Side::Right : Side::Left;
    h.tracked = w.tracked != 0;
    h.confidence = w.confidence;
    for (int j = 0; j < kJointCount; ++j) {
        h.joints[j].pose = to_pose(w.joints[j].pose);
        h.joints[j].radius = w.joints[j].radius;
    }
    return h;
}

}  // namespace fht
