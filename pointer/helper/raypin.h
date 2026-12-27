// The spot a held pinch keeps the hand's laser on. A pinch locks the ray's direction at its begin, but
// the ray starts at the hand, and the hand moves: a scroll by tens of centimetres, a tap by one or
// more. With the direction alone held, the whole ray slid along with it, and the dot wandered over the
// panel (user, 2026-12-26: "when I am dragging with three finger scroll the laser constantly is drifting
// in weird ways", and "when I do regular taps"). So once a pose along the locked aim has gone out, what
// it met is kept as a point in the room, and the ray goes from wherever the hand is to that point: all
// through a three-finger or middle pinch, and until a pinch has turned enough to drag.
//
// Header-only and free of OpenVR: pointer/tests/raypin-test.cpp.
#pragma once

#include "../common/vec3.h"

#include <algorithm>
#include <cmath>

namespace raypin {

inline constexpr double kNearest = 0.05;   // a hand this close to the spot keeps the direction it had (m)

class Pin {
public:
    bool On() const { return on_; }
    void Set(md::Vec3 at) { at_ = at, on_ = true; }
    // The direction from `from` to the spot, in degrees (vec3.h's Direction), the pitch within
    // +-maxPitch. False, with both left as they are: no spot yet, or the hand is at it.
    bool Aim(md::Vec3 from, double maxPitch, double &yaw, double &pitch) const {
        const md::Vec3 d = at_ - from;
        if (!on_ || md::Length(d) < kNearest) return false;
        const md::Vec3 n = md::Normalize(d);
        yaw = std::atan2(-n.x, -n.z) * 180 / M_PI;
        pitch = std::clamp(std::asin(std::clamp(n.y, -1.0, 1.0)) * 180 / M_PI, -maxPitch, maxPitch);
        return true;
    }

private:
    bool on_ = false;
    md::Vec3 at_;
};

}  // namespace raypin
