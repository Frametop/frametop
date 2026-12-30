// The 3D mouse kept on one panel (mouse_lock, issue 149): ft-screens names the panel and the part of its texture the
// window has ("confine KEY U0 V0 U1 V1", each second), and the pointer's direction may not leave it. Against an edge
// the pointer slides along it, as a cursor does at a monitor's edge.
//
// Whether a direction lands there is the caller's: a ray against the overlay as SteamVR has it, curved or turned any
// way. So the edge is searched for, between the direction asked for and one known to be inside: the rectangle's
// middle. Not from the last direction that was on it: seen from the eye a flat panel's top edge isn't a line of one
// pitch, so from a top corner every step toward the middle starts by leaving the panel, and the pointer stuck there.
//
// Header only, no OpenVR: pointer/tests/confine-test.cpp.
#pragma once

#include <cmath>

namespace confine {

inline constexpr int kSteps = 12;             // halvings: an edge to a few thousandths of a degree
inline constexpr double kMiddleNear = 0.1;    // the middle known still is one: within this much of the rectangle's size

struct Rect {
    double u0 = 0, v0 = 0, u1 = 1, v1 = 1;
    bool Has(double u, double v, double inset = 0) const {
        const double x = (u1 - u0) * inset, y = (v1 - v0) * inset;
        return u >= u0 + x && u <= u1 - x && v >= v0 + y && v <= v1 - y;
    }
};

class Keeper {
public:
    void Forget() { *this = Keeper(); }
    // yaw, pitch (degrees): the direction asked for, brought back onto the rectangle.
    // on(yaw, pitch): it lands there. uv(yaw, pitch, u, v): where on the panel it lands, inside the rectangle or not.
    // False, with both left as they are, when no direction is known to land on the panel (it or the head moved
    // away): the caller finds one, for StartAt.
    template <class On, class Uv>
    bool Keep(On &&on, Uv &&uv, const Rect &rect, double &yaw, double &pitch) {
        if (on(yaw, pitch)) return yaw_ = yaw, pitch_ = pitch, last_ = true;
        if (!Middle(uv, rect) || !on(midYaw_, midPitch_)) return false;
        double to = yaw;
        while (to - midYaw_ > 180) to -= 360;
        while (to - midYaw_ < -180) to += 360;
        const auto yawAt = [&](double p) { return midYaw_ + (to - midYaw_) * Edge([&](double k) { return on(midYaw_ + (to - midYaw_) * k, p); }); };
        const auto pitchAt = [&](double y) { return midPitch_ + (pitch - midPitch_) * Edge([&](double k) { return on(y, midPitch_ + (pitch - midPitch_) * k); }); };
        double best = 1e18, y = midYaw_, p = midPitch_;
        const auto offer = [&](double cy, double cp) {
            const double d = std::hypot(cy - to, cp - pitch);
            if (d < best) best = d, y = cy, p = cp;
        };
        // past the top or bottom edge only, or past a side only; else past a corner
        if (on(to, midPitch_)) offer(to, pitchAt(to));
        if (on(midYaw_, pitch)) offer(yawAt(pitch), pitch);
        if (best > 1e17) {
            const double side = yawAt(midPitch_), top = pitchAt(midYaw_);
            offer(side, pitchAt(side));
            if (on(midYaw_, top)) offer(yawAt(top), top);
        }
        yaw = yaw_ = y, pitch = pitch_ = p, last_ = true;
        return true;
    }
    // A direction that lands on the panel.
    void StartAt(double yaw, double pitch) { yaw_ = yaw, pitch_ = pitch, last_ = true, mid_ = false; }

private:
    // The largest k in 0..1 that is on, from a 0 that is.
    template <class At>
    static double Edge(At &&at) {
        if (at(1)) return 1;
        double lo = 0, hi = 1;
        for (int i = 0; i < kSteps; ++i) {
            const double mid = (lo + hi) / 2;
            (at(mid) ? lo : hi) = mid;
        }
        return lo;
    }
    // The direction of the rectangle's middle, walked to from the last known one (Newton's method on where rays land).
    template <class Uv>
    bool Middle(Uv &uv, const Rect &rect) {
        const double cu = (rect.u0 + rect.u1) / 2, cv = (rect.v0 + rect.v1) / 2;
        const double nearU = (rect.u1 - rect.u0) * kMiddleNear, nearV = (rect.v1 - rect.v0) * kMiddleNear;
        double u, v, y = midYaw_, p = midPitch_;
        if (!mid_ || !uv(y, p, u, v)) {
            y = yaw_, p = pitch_;
            if (!last_ || !uv(y, p, u, v)) return mid_ = last_ = false;
        }
        for (int i = 0; i < 12 && (std::fabs(u - cu) > nearU || std::fabs(v - cv) > nearV); ++i) {
            double uy, vy, up, vp, e = 0.05, f = 0.05;
            if (!uv(y + e, p, uy, vy) && !uv(y + (e = -e), p, uy, vy)) return mid_ = false;
            if (!uv(y, p + f, up, vp) && !uv(y, p + (f = -f), up, vp)) return mid_ = false;
            const double a = (uy - u) / e, b = (up - u) / f, c = (vy - v) / e, d = (vp - v) / f, det = a * d - b * c;
            if (std::fabs(det) < 1e-12) return mid_ = false;
            double dy = (d * (cu - u) - b * (cv - v)) / det, dp = (a * (cv - v) - c * (cu - u)) / det;
            double nu, nv;
            int halve = 0;
            for (; halve < 8 && !uv(y + dy, p + dp, nu, nv); ++halve) dy /= 2, dp /= 2;
            if (halve == 8) return mid_ = false;
            y += dy, p += dp, u = nu, v = nv;
        }
        if (!rect.Has(u, v)) return mid_ = false;
        return midYaw_ = y, midPitch_ = p, mid_ = true;
    }
    bool last_ = false, mid_ = false;
    double yaw_ = 0, pitch_ = 0, midYaw_ = 0, midPitch_ = 0;
};

}  // namespace confine
