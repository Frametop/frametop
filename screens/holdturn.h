// Turning a panel a controller holds (user, 2026-12-26: "if they press trigger and then grip they can rotate
// the display similar to what you can do with mouse left click and right click"). With the grip squeezed
// as well, the panel stays where it is and the controller's aim turns it about the point it was held by:
// aimed left or right it turns about the upright line there, up or down about your left-right one, as the
// 3D mouse's right-drag does (pointer/helper/devpose.h's TiltAbout). Let go of the grip, the carry goes on.
// The input relay reads the grip (input/holdgrip.py). Header only, no OpenVR: screens/tests/holdturn-test.cpp.
#pragma once

#include "posemath.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace holdturn {

constexpr double kGain = 2;            // the panel turns this times the aim: a wrist turns only so far
constexpr double kMostPitch = 80;      // degrees up or down in one squeeze, as the mouse's
constexpr double kSmoothS = 0.05;      // the hand's shake, doubled by the gain, is evened out over this
constexpr int64_t kStaleMs = 350;      // the relay says it again each 100 ms (holdgrip.py's REPEAT)

// The grip of the controller that holds a panel. One already squeezed as the hold began doesn't count until
// it's let go: many hold a controller that way.
class Grip {
public:
    void Reset() { *this = Grip{}; }
    void Said(bool down, int64_t nowMs) {
        if (!down) armed_ = true;
        down_ = down, atMs_ = nowMs;
    }
    bool Turns(int64_t nowMs) const { return armed_ && down_ && nowMs - atMs_ < kStaleMs; }

private:
    bool armed_ = false, down_ = false;
    int64_t atMs_ = 0;
};

// "left|right 1|0", after the relay's "holdgrip ".
inline bool Parse(const char *words, bool *right, bool *down) {
    char side[8], more;
    int v;
    if (std::sscanf(words, "%7s %d %c", side, &v, &more) != 2 || (v != 0 && v != 1)) return false;
    *right = !std::strcmp(side, "right");
    if (!*right && std::strcmp(side, "left")) return false;
    *down = v == 1;
    return true;
}

// Where a laser points: radians left (as a turn about up) and up.
struct Aim {
    double yaw = 0, pitch = 0;
};
template <class M>
Aim AimOf(const M &laser) {   // along its -z
    return {std::atan2(double(laser.m[0][2]), double(laser.m[2][2])), std::asin(std::clamp(-double(laser.m[1][2]), -1.0, 1.0))};
}

// One squeeze's turn: from the panel's pose and the aim as it began.
template <class M>
class Turn {
public:
    void Begin(const M &panel, const double pivot[3], Aim aim) {
        from_ = panel, start_ = last_ = aim;
        for (int k = 0; k < 3; ++k) pivot_[k] = pivot[k];
        yaw_ = pitch_ = shownYaw_ = shownPitch_ = 0;
    }
    M Step(Aim aim, double seconds) {
        yaw_ += kGain * std::remainder(aim.yaw - last_.yaw, 2 * M_PI);
        const double most = kMostPitch * M_PI / 180;
        pitch_ = std::clamp(pitch_ + kGain * (aim.pitch - last_.pitch), -most, most);
        last_ = aim;
        const double k = 1 - std::exp(-std::max(0.0, seconds) / kSmoothS);
        shownYaw_ += k * (yaw_ - shownYaw_), shownPitch_ += k * (pitch_ - shownPitch_);
        return Pose();
    }
    M Pose() const {
        const M there = posemath::Translation<M>(pivot_[0], pivot_[1], pivot_[2]);
        const M back = posemath::Translation<M>(-pivot_[0], -pivot_[1], -pivot_[2]);
        // pitch about where you aimed's own side-to-side line, then yaw about up
        const M turn = posemath::Mul(posemath::Mul(About(start_.yaw + shownYaw_), Lean(shownPitch_)), About(-start_.yaw));
        return posemath::Mul(posemath::Mul(there, turn), posemath::Mul(back, from_));
    }

private:
    static M About(double a) {
        M m = posemath::Identity<M>();
        m.m[0][0] = m.m[2][2] = float(std::cos(a)), m.m[0][2] = float(std::sin(a)), m.m[2][0] = -m.m[0][2];
        return m;
    }
    static M Lean(double a) {
        M m = posemath::Identity<M>();
        m.m[1][1] = m.m[2][2] = float(std::cos(a)), m.m[2][1] = float(std::sin(a)), m.m[1][2] = -m.m[2][1];
        return m;
    }
    M from_{};
    double pivot_[3] = {};
    Aim start_, last_;
    double yaw_ = 0, pitch_ = 0, shownYaw_ = 0, shownPitch_ = 0;
};

}  // namespace holdturn
