#include "touchreader.h"

#include <algorithm>
#include <cmath>

namespace desk {

namespace {
constexpr float kDeskBelowTipMm = 7;   // the desk is this far below the fingertip points of a hand resting flat
constexpr float kReachMm = 150, kBesideMm = 300;
}  // namespace

void TouchReader::reset() {
    if (!fresh_) st_ = State{};
    fresh_ = true;
}

void TouchReader::features(const Hand &h, bool right, const Board &b, const Area &pad, float out[kInput]) {
    for (size_t i = 0; i < kPoints; ++i) {
        const Vec3 p = b.mm(h.pts[i]) - Vec3{pad.x, pad.y, kDeskBelowTipMm};
        out[3 * i] = right ? p.x : -p.x;   // the model knows right hands: a left one goes in mirrored
        out[3 * i + 1] = p.y, out[3 * i + 2] = p.z;
    }
    out[63] = h.confidence;
    out[64] = 1;   // the hand's size against an average one: the model barely reacts to it
    std::copy(h.features.begin(), h.features.end(), out + 65);
}

bool TouchReader::step(const Hand &h, bool right, const Board &b, const Area &pad, Touch &out) {
    if (!model_ || !b.valid || !h.seen) return reset(), false;
    const Vec3 palm = b.mm(h.pts[kPalm]) - Vec3{pad.x, pad.y, kDeskBelowTipMm};
    if (-palm.z > kReachMm || palm.z > 50 || std::hypot(palm.x, palm.y) > kBesideMm) return reset(), false;
    float in[kInput], o[kTouchDigits * 5];
    features(h, right, b, pad, in);
    if (!model_(in, o, st_)) return false;
    fresh_ = false;
    for (size_t d = 0; d < kTouchDigits; ++d) {
        out.chance[d] = o[5 * d];
        out.speed[d] = {right ? o[5 * d + 1] : -o[5 * d + 1], -o[5 * d + 2]};
    }
    return true;
}

bool over_pad(const Board &b, const Area &pad, const HandPoints &p, bool was) {
    if (!b.valid) return false;
    const float margin = was ? 20 : 0, above = was ? 80 : 50;
    for (int tip : {kIndexTip, kMiddleTip}) {
        const Vec3 at = b.mm(p[static_cast<size_t>(tip)]);
        const float up = kDeskBelowTipMm - at.z;
        if (outside(pad, at.x, at.y) <= margin && up <= above && up >= -40) return true;
    }
    return false;
}

}  // namespace desk
