// A hand controller's motion for SteamVR: its velocity and the age of what its pose shows, so SteamVR
// moves it on to the time each frame is shown (DriverPose_t vecVelocity, poseTimeOffset) instead of
// showing it where the hand was a frame or more ago (user, 2026-12-08: tracking "seems to be a lot
// lower" in games; ft-hands ran at its 30 Hz there, but a game saw each frame late and as a step).
//
// The pose is the aim filter's output, taken every SteamVR frame (rayaim.h, AimAt and HeldAt). That
// filter slides its input from the sample before to the newest over one frame interval, starting
// when the newest arrives, and low-passes it (fh_smooth.h, Point), so its output moves smoothly in
// SteamVR's time, about a frame interval and the tracker's latency behind the hand.
//
//  - The velocity is the output's own over SteamVR's time, low-passed (kTau): the output is smooth
//    there, at 15, 30 or 60 Hz tracking alike. (Measured over the time the pose shows instead, it
//    swung by a third at 60 Hz, where frames land on 90 Hz SteamVR frames two in three: council,
//    2026-12-08.)
//  - The age is the tracker's latency (capture to read) and its frame interval, each averaged over
//    frames: steady from one SteamVR frame to the next, since SteamVR moves the pose on by
//    velocity x age and an age that steps makes the pose step. It leaves out the low-pass's own lag,
//    so the pose still trails a little rather than overshoots.
//  - A frame overdue (half an interval late) fades the velocity out (kFade), so a hand the tracker
//    lost or that stopped isn't carried on and snapped back; none at all past kStale.
//  - Reset() when the pose's meaning changes (the desktop's ray to a game's held aim, a trim):
//    the jump isn't motion.
//
// No angular velocity: OpenVR's header doesn't say which frame it's in, and a wrong guess spins the
// controller. Header-only, no OpenVR; seconds on CLOCK_MONOTONIC.
#pragma once

#include "pose.h"

#include <algorithm>
#include <cmath>

namespace fthand {

class PoseMotion {
public:
    static constexpr double kMaxAge = 0.12;    // the most SteamVR is asked to move a pose on by (s)
    static constexpr double kStale = 0.15;     // no frame for this long: no velocity (s)
    static constexpr double kMaxSpeed = 6;     // faster than this between two SteamVR frames is a jump (m/s)
    static constexpr double kTau = 0.04;       // the velocity's low-pass (s)
    static constexpr double kFade = 0.03;      // an overdue frame's velocity fade (s)
    static constexpr double kAvg = 0.1;        // each frame's weight in the latency and interval averages

    // A tracker frame captured at capture, read at now.
    void Frame(double capture, double now) {
        if (have_) {
            const double dt = capture - capture_;
            if (dt > 1e-4 && dt < kStale) interval_ = haveInterval_ ? interval_ + (dt - interval_) * kAvg : dt, haveInterval_ = true;
        }
        const double latency = std::clamp(now - capture, 0.0, kStale);   // (a stale first frame mustn't linger)
        latency_ = have_ ? latency_ + (latency - latency_) * kAvg : latency;
        capture_ = capture, arrival_ = now, have_ = true;
    }

    // The pose at now (the filter's output there): the velocity follows it.
    void Sample(const Pose &p, double now) {
        const double dt = now - t_;
        if (sampled_ && dt <= 1e-4) return;   // the same SteamVR frame again
        if (!sampled_ || dt > 0.1) {
            vel_ = {};
        } else {
            const Vec3 v = (p.p - p_) * (1 / dt);
            if (md::Length(v) > kMaxSpeed) vel_ = {};   // a jump, not motion: from rest again
            else vel_ = vel_ + (v - vel_) * (1 - std::exp(-dt / kTau));
        }
        p_ = p.p, t_ = now, sampled_ = true;
    }

    // What SteamVR gets: the velocity, faded once a frame is overdue, and the age to move it on by.
    Vec3 Velocity(double now) const {
        if (!have_ || now - arrival_ > kStale) return {};
        const double overdue = now - arrival_ - (haveInterval_ ? 1.5 * interval_ : 0.05);
        return overdue > 0 ? vel_ * std::exp(-overdue / kFade) : vel_;
    }
    double Offset(double now) const {
        if (!have_ || now - arrival_ > kStale) return 0;
        return std::min(kMaxAge, latency_ + (haveInterval_ ? interval_ : 0));
    }

    // Lost, or the pose means something else now: the next frame starts again.
    void Reset() { *this = PoseMotion(); }

private:
    double capture_ = 0, arrival_ = 0, latency_ = 0, interval_ = 0, t_ = 0;
    bool have_ = false, haveInterval_ = false, sampled_ = false;
    Vec3 p_, vel_;
};

}  // namespace fthand
