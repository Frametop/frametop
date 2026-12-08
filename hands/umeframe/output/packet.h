// Builds and reads wire packets. The Frame daemon (and the fake-hand tool) fill a HandFrame per hand.
#pragma once
#include "fht/hand.h"
#include "fht/protocol.h"

namespace fht {

struct HandFrame {
    HandState hand;
    Pose aim;
    float pinch[4] = {0, 0, 0, 0};  // index, middle, ring, pinky
    float grip = 0;
    uint8_t buttons = 0;            // wire::Buttons
    uint8_t gestures = 0;           // wire::Gestures
};

wire::Packet make_packet(const HandFrame& left, const HandFrame& right, uint32_t sequence, int64_t timestamp_ns);

// Validates magic/version/size. Returns false for anything else (wrong program, old version).
bool read_packet(const void* data, int size, wire::Packet& out);

// Unpack one wire hand back into our types.
HandState to_hand_state(const wire::Hand& h);
Pose to_pose(const wire::Pose& p);

}  // namespace fht
