// The 3D mouse kept on one panel (mouse_lock, issue 149): ft-screens names the panel ("confine KEY [U0 V0 U1 V1]",
// each second; the rectangle is one window on a desktop screen), and the pointer's direction may not leave it.
// Against an edge the pointer slides along it, as a cursor does at a monitor's edge.
//
// Whether a direction lands on the panel is the caller's (a ray against the overlay as SteamVR has it, curved or
// turned any way), so the edge is searched for between the last direction that landed there and the one asked for.
//
// Header only, no OpenVR: pointer/tests/confine-test.cpp.
#pragma once

#include <cmath>

namespace confine {

inline constexpr int kSteps = 10;   // halvings: an edge to a thousandth of the move

class Keeper {
public:
    void Forget() { has_ = false; }
    // yaw, pitch (degrees): the direction asked for, brought back onto the panel. on(yaw, pitch): it lands there.
    // False, with both left as they are, when nothing is known to land there (the panel or the head moved away
    // from the last direction): the caller aims at the panel's middle.
    template <class On>
    bool Keep(On &&on, double &yaw, double &pitch) {
        if (on(yaw, pitch)) return yaw_ = yaw, pitch_ = pitch, has_ = true;
        if (!has_ || !on(yaw_, pitch_)) return has_ = false;
        double toYaw = yaw;
        while (toYaw - yaw_ > 180) toYaw -= 360;
        while (toYaw - yaw_ < -180) toYaw += 360;
        Reach(on, toYaw, pitch);
        Reach(on, toYaw, pitch_);   // (along the edge it met: across, then up or down)
        Reach(on, yaw_, pitch);
        yaw = yaw_, pitch = pitch_;
        return true;
    }

private:
    // As far as it goes from where it is towards that direction.
    template <class On>
    void Reach(On &on, double yaw, double pitch) {
        const double y0 = yaw_, p0 = pitch_;
        if (y0 == yaw && p0 == pitch) return;
        if (on(yaw, pitch)) return void((yaw_ = yaw, pitch_ = pitch));
        double lo = 0, hi = 1;
        for (int i = 0; i < kSteps; ++i) {
            const double mid = (lo + hi) / 2;
            (on(y0 + (yaw - y0) * mid, p0 + (pitch - p0) * mid) ? lo : hi) = mid;
        }
        yaw_ = y0 + (yaw - y0) * lo, pitch_ = p0 + (pitch - p0) * lo;
    }
    bool has_ = false;
    double yaw_ = 0, pitch_ = 0;
};

}  // namespace confine
