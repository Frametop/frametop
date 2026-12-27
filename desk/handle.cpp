#include "handle.h"

#include <algorithm>
#include <cmath>

namespace desk {

namespace {
constexpr float kCloseMm = 20, kOpenMm = 36;     // thumb tip to index tip: a pinch begins under the one, ends over the other
constexpr float kReachMm = 14, kSmoothS = 0.06f, kTurnFrom = 0.10f;   // radians the hand turns before the keyboard does

Vec3 pinch_point(const HandPoints &p) { return (p[kThumbTip] + p[kIndexTip]) * 0.5f; }
float gap(const HandPoints &p) { return length(p[kThumbTip] - p[kIndexTip]) * 1000; }
float heading(const HandPoints &p) {
    const Vec3 d = p[kIndexKnuckle] - p[kWrist];
    return std::atan2(d.x, d.z);
}
float wrapped(float a) { return std::remainder(a, 2 * static_cast<float>(M_PI)); }
}  // namespace

bool Handle::step(int64_t ns, const Hand hands[2], bool pad_right, Board &b) {
    const float dt = std::clamp(static_cast<float>(ns - last_) * 1e-9f, 0.0f, 0.1f);
    last_ = ns;
    if (hand_ < 0) {
        for (int h = 0; h < 2; ++h) {
            if (!hands[h].seen) continue;
            const Vec3 at = b.mm(pinch_point(hands[h].pts));
            const bool on = gap(hands[h].pts) < kCloseMm && at.z > -60 && at.z < 30 && outside(handle_area(pad_right), at.x, at.y) <= kReachMm;
            closing_[h] = on ? closing_[h] + 1 : 0;
            if (closing_[h] < 3) continue;
            hand_ = h, opening_ = 0, from_ = b;
            pinch0_ = pinch_ = pinch_point(hands[h].pts), turn0_ = heading(hands[h].pts), turn_ = 0;
            break;
        }
        return false;
    }
    const Hand &h = hands[hand_];
    opening_ = !h.seen || gap(h.pts) > kOpenMm ? opening_ + 1 : 0;
    if (opening_ >= (h.seen ? 2 : 15)) return clear(), true;
    if (opening_) return false;   // where it was let go, not where the opening fingers went
    const float k = 1 - std::exp(-dt / kSmoothS);
    pinch_ = pinch_ + (pinch_point(h.pts) - pinch_) * k;
    turn_ += (wrapped(heading(h.pts) - turn0_) - turn_) * k;
    const float t = turn_ > kTurnFrom ? turn_ - kTurnFrom : turn_ < -kTurnFrom ? turn_ + kTurnFrom : 0, c = std::cos(t), s = std::sin(t);
    auto turned = [&](Vec3 v) { return Vec3{v.x * c + v.z * s, v.y, v.z * c - v.x * s}; };   // about the room's up
    Vec3 origin = pinch_ + turned(from_.origin - pinch0_);
    origin.y = from_.origin.y;
    b = Board::level(origin, turned(from_.x));
    return false;
}

}  // namespace desk
