// The hands' scroll on Frametop's panels, as on a touch screen (user, 2026-12-09: "have it behave more like
// on a touch screen where you can drag and it follows your hand based on how much you move, but it also
// accepts acceleration so you can fling scroll"). SteamVR's own laser scrolls with a thumbstick, at most 20
// notches a second; here the content follows the hand instead, and a flick lets it go on.
//
// A three-finger pinch held (pointer/driver/hands/chords.h) sends how far the hand has moved since, in metres
// (x right, y up). Past kSlop it scrolls the way it first went, up and down or sideways: kPerMetre notches a
// metre, times more the faster the hand goes (kAccel), times the speed set (Frametop Settings' Hands page,
// negative inverted). Let go with the hand moving, it goes on at that speed and slows to a stop (kFlingTau).
//
// Plain logic, no OpenVR: screens/tests/handscroll-test.cpp. Times are seconds, any clock.
#pragma once

#include <algorithm>
#include <cmath>

namespace handscroll {

inline constexpr double kSlop = 0.005;        // moved this far before anything scrolls (m)
inline constexpr double kPerMetre = 120;      // notches a metre, moved slowly: 10 cm is 12
inline constexpr double kAccel = 1.5;         // this much more on top once the hand goes kFast
inline constexpr double kSlow = 0.15, kFast = 0.8;   // m/s: the gain grows between them
inline constexpr double kFollow = 0.03;       // the content's lag behind the hand, which smooths 30 Hz tracking (s)
inline constexpr double kVelocity = 0.06;     // the hand speed's low-pass (s)
inline constexpr double kFlingFrom = 0.25;    // let go at least this fast: a fling (m/s)
inline constexpr double kFlingMax = 160;      // ...which starts at most this fast, times the speed set over 1 (notches/s)
inline constexpr double kFlingTau = 0.45;     // ...and slows by e in this long (s)
inline constexpr double kFlingEnd = 2;        // ...until this slow (notches/s)
inline constexpr double kLost = 0.4;          // a held one not heard of for this long has ended, with no fling (s)
inline constexpr double kGrain = 0.05;        // notches go out in multiples of this (6 of a wheel's 120ths)

class Scroll {
public:
    // A held scroll's word: its number, the hand's offset since it began (m), and the speed set.
    void Word(int id, double x, double y, double rate, double now) {
        if (!held_ || id != id_) *this = Scroll(), held_ = true, id_ = id;
        target_[0] = x, target_[1] = y, rate_ = rate, heard_ = now;
    }
    // It let go: a fling if the hand was moving.
    void End(int id) {
        if (!held_ || id != id_) return;
        held_ = false;
        if (axis_ < 0 || std::fabs(vel_) < kFlingFrom) return Stop();
        const double most = kFlingMax * std::max(1.0, std::fabs(rate_));
        fling_ = std::clamp(vel_ * Gain(), -most, most);
    }
    void Stop() { *this = Scroll(); }

    bool Held() const { return held_; }
    bool Flinging() const { return fling_ != 0; }

    // Each frame: the notches to scroll now (dx right, dy down, as FT_SCROLL). False: none.
    bool Take(double now, double *dx, double *dy) {
        const double dt = taken_ ? std::clamp(now - at_, 0.0, 0.1) : 0;
        taken_ = true, at_ = now, *dx = *dy = 0;
        if (dt <= 0) return false;
        double moved = 0;
        if (held_) {
            if (now - heard_ > kLost) return Stop(), false;
            if (axis_ < 0) {
                if (std::hypot(target_[0], target_[1]) < kSlop) return false;
                axis_ = std::fabs(target_[1]) >= std::fabs(target_[0]) ? 1 : 0;
                shown_ = target_[axis_] > 0 ? kSlop : -kSlop;
            }
            const double step = (target_[axis_] - shown_) * (1 - std::exp(-dt / kFollow));
            shown_ += step;
            vel_ += (step / dt - vel_) * (1 - std::exp(-dt / kVelocity));
            moved = step * Gain();
        } else if (fling_ != 0) {
            moved = fling_ * dt;
            fling_ *= std::exp(-dt / kFlingTau);
            if (std::fabs(fling_) < kFlingEnd) fling_ = 0;
        } else {
            return false;
        }
        owed_ += moved;
        const double n = std::trunc(owed_ / kGrain) * kGrain;
        if (n == 0) return false;
        owed_ -= n;
        // the content goes with the hand: up is a wheel's down, right its left
        (axis_ ? *dy : *dx) = axis_ ? n : -n;
        return true;
    }

private:
    // Notches for a metre at the hand's speed now.
    double Gain() const {
        return kPerMetre * rate_ * (1 + kAccel * std::clamp((std::fabs(vel_) - kSlow) / (kFast - kSlow), 0.0, 1.0));
    }

    bool held_ = false, taken_ = false;
    int id_ = 0, axis_ = -1;       // (axis: 0 sideways, 1 up and down, -1 not yet)
    double target_[2] = {0, 0}, shown_ = 0, vel_ = 0, rate_ = 1, fling_ = 0, owed_ = 0;
    double heard_ = 0, at_ = 0;
};

}  // namespace handscroll
