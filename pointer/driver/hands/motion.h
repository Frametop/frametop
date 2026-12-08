// A hand controller's motion for SteamVR: its velocity and the age of what its pose shows, so SteamVR
// moves it on to the time each frame is shown (DriverPose_t vecVelocity, poseTimeOffset) instead of
// showing it where the hand was a frame or more ago (user, 2026-12-08: tracking "seems to be a lot
// lower" in games; ft-hands ran at its 30 Hz there, but a game saw each frame late and as a step).
//
// The pose is the aim filter's output, taken every SteamVR frame (rayaim.h, AimAt and HeldAt). That
// filter slides its input from the sample before to the newest over one frame interval, starting
// when the newest arrives (fh_smooth.h, Point), so at time now the pose shows the hand at a time
// between the two capture times. Age is now minus that time. Everything comes from the frames' own
// capture times, so it holds at 15, 30 or 60 Hz (HANDS_MAX_HZ, HANDS_FULL_RATE) alike.
//
// The velocity is the pose's own, over the time it shows (at least kMinStep), lightly low-passed. No angular
// velocity: OpenVR's header doesn't say which frame it's in, and a wrong guess spins the controller.
// Header-only, no OpenVR; seconds on CLOCK_MONOTONIC.
#pragma once

#include "pose.h"

#include <algorithm>
#include <cmath>

namespace fthand {

class PoseMotion {
public:
    static constexpr double kMaxAge = 0.15;    // older than this (a stalled tracker): no velocity, no move on (s)
    static constexpr double kMaxSpeed = 6;     // faster than this between two SteamVR frames is a jump, not motion (m/s)
    static constexpr double kMaxSlide = 0.1;   // fh_smooth.h's kMaxSlide
    static constexpr double kTau = 0.02;       // the velocity's low-pass (s)
    static constexpr double kMinStep = 0.004;  // the least time shown between two velocity steps (s)

    // A tracker frame captured at capture, read at now.
    void Frame(double capture, double now) {
        prev_ = have_ ? capture_ : capture;
        capture_ = capture, arrival_ = now, have_ = true;
    }

    // The pose at now (the filter's output there): the velocity follows it, measured against the time
    // the pose shows rather than now, since at 60 Hz the slide is often done before the next frame
    // arrives on SteamVR's 90 Hz frames and waits there.
    void Sample(const Pose &p, double now) {
        const double shown = now - Age(now);
        if (!sampled_ || now - t_ > 0.1 || shown < shown_) {
            vel_ = {};
        } else if (shown - shown_ >= kMinStep) {
            const double dt = shown - shown_;
            const Vec3 v = (p.p - p_) * (1 / dt);
            if (md::Length(v) > kMaxSpeed) {
                vel_ = {};   // a jump (desktop aim to a game's held aim, a recentre): start again from rest
            } else {
                const double k = 1 - std::exp(-dt / kTau);
                vel_ = vel_ + (v - vel_) * k;
            }
        } else {
            t_ = now;
            return;   // too little time shown since the last step: wait for more
        }
        p_ = p.p, t_ = now, shown_ = shown, sampled_ = true;
    }

    // How old what the pose at now shows is (s, 0 when there's been no frame).
    double Age(double now) const {
        if (!have_) return 0;
        const double dt = capture_ - prev_;
        if (dt <= 1e-4) return std::max(0.0, now - capture_);
        const double slide = std::min(dt, kMaxSlide);
        const double u = std::clamp((now - arrival_) / slide, 0.0, 1.0);
        return std::max(0.0, now - (prev_ + u * dt));
    }

    // What SteamVR gets: the velocity, and the age to move it on by (both 0 past kMaxAge).
    Vec3 Velocity(double now) const { return Age(now) <= kMaxAge ? vel_ : Vec3{}; }
    double Offset(double now) const { return Age(now) <= kMaxAge ? Age(now) : 0; }

    // Lost: the next frame starts again.
    void Reset() { *this = PoseMotion(); }

private:
    double prev_ = 0, capture_ = 0, arrival_ = 0, t_ = 0, shown_ = 0;
    bool have_ = false, sampled_ = false;
    Vec3 p_, vel_;
};

}  // namespace fthand
