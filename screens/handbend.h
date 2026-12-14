// The shared space's bends laid on the drawn hands (ft-handview): where a hand meets one of its
// things, FrameSpace says how the hand's picture is to bend so it stops there instead of going in
// (handpose.h), a finger resting on a block, a fist round a rod's grip. Each side's bend eases in and
// out over kEaseMs, so a hand doesn't snap when a bend starts, changes or stops, and one that isn't
// heard again for handpose::kFreshNs eases out. Only the picture bends: the pointer, the pinches and
// the space's own input all go by the tracked hand.
//
// No GPU or SteamVR calls (screens/tests/handbend-test.cpp).
#pragma once

#include "handpose.h"

#include <cmath>
#include <cstdint>
#include <vector>

namespace handbend {

constexpr double kEaseMs = 30;

class Bends {
public:
    // A list heard (handpose::Decode's).
    void Take(const std::vector<handpose::Hand> &hands, int64_t nowNs) {
        heardNs_ = nowNs, contacts_ = 0;
        for (int side = 0; side < 2; ++side) want_[side] = handpose::Hand{};
        for (const handpose::Hand &h : hands) want_[h.right ? 1 : 0] = h, contacts_ += int(h.contacts);
    }
    void SetOn(bool on) { on_ = on; }
    bool on() const { return on_; }
    // Joints bent in the last list heard, while it's fresh.
    int contacts(int64_t nowNs) const { return fresh(nowNs) ? contacts_ : 0; }

    // Eases SIDE's bend on to NOW_NS and lays it on `p` (the drawn hand's joints): whether it moved them.
    bool Lay(int side, float p[21][3], int64_t nowNs) {
        Side &s = side_[side ? 1 : 0];
        const double dt = s.atNs ? std::fmin(std::fmax((nowNs - s.atNs) / 1e6, 0.0), 100.0) : 1e9;
        s.atNs = nowNs;
        const bool want = on_ && fresh(nowNs) && want_[side ? 1 : 0].contacts > 0;
        const float k = float(1 - std::exp(-dt / kEaseMs));
        s.moving = false;
        for (int j = 0; j < 21; ++j)
            for (int i = 0; i < 3; ++i) {
                const float to = want ? want_[side ? 1 : 0].d[j][i] : 0.f;
                s.d[j][i] += (to - s.d[j][i]) * k;
                if (std::fabs(to - s.d[j][i]) < 0.0002f) s.d[j][i] = to;
                else s.moving = true;
            }
        float most = 0;
        for (const auto &j : s.d)
            for (const float v : j) most = std::fmax(most, std::fabs(v));
        return most > 0 && handpose::Bend(s.d, 1, p);
    }
    // Still on its way to what was last heard: it's to be drawn again.
    bool easing(int side) const { return side_[side ? 1 : 0].moving; }

private:
    bool fresh(int64_t nowNs) const { return nowNs - heardNs_ <= handpose::kFreshNs; }
    struct Side {
        float d[21][3] = {};
        int64_t atNs = 0;
        bool moving = false;
    };
    handpose::Hand want_[2];
    Side side_[2];
    int64_t heardNs_ = INT64_MIN / 2;
    int contacts_ = 0;
    bool on_ = true;
};

}  // namespace handbend
