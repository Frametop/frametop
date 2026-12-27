// fh_shoulder - the hand ray's shoulder, moved by the hand instead of the head. The ray
// (fh_ray.h) runs from an estimated shoulder through the knuckles, and the only thing that
// estimate has to go by is the head: each turn and lean carries it along, though a hand held still
// means the real shoulder stayed about where it was. With 40 cm between the two, 5 cm there turn
// the ray 7 degrees. User, 2026-12-26: "the laser seems to be drifting left and right quite a bit
// ... it may be correlating with head movement". Two recordings of that evening (4.5 min, the right
// hand): with the hand still (under 1 cm in 0.5 s) the ray turned 3.4 and 1.7 deg rms sideways in
// each half second, all but 0.7 from the shoulder; 7.3 and 5.0 while the head turned.
//
// So the shoulder goes to the body model's only as the hand moves, when nobody sees it:
// - what the hand and the model's shoulder do together (walking, turning in a chair) moves it at
//   once, whole;
// - the rest of the way to the model goes by how far the hand has moved: 1/e left after `travel`
//   (0.2 m), and by time, so a hand held still for long ends up right too: `settle` (4 s);
// - it's never more than kLeash from the model's.
// On those recordings the still hand's 3.4 and 1.7 became 0.8 and 0.6 deg, and 7.3 and 5.0 with the
// head turning 1.7 and 1.2, with the ray as near the palm's own direction as before (p50 2.8 and 2.6
// deg off it, from 2.5 and 3.0). A plain low-pass of the shoulder (1 s) left twice the drift or more
// and lagged a moving hand (4 deg off the palm).
//
// Header-only C++17, no dependencies: pointer/tests/handshoulder-test.cpp.
#pragma once

#include "fh_smooth.h"

#include <algorithm>
#include <cmath>

namespace fhray {

class HandLedShoulder {
public:
    static constexpr double kLeash = 0.25;     // m
    static constexpr double kHandTau = 0.05;   // the knuckles, low-passed: their jitter isn't a move (s)
    static constexpr double kStill = 0.03;     // ...nor is a drift this slow (m/s)
    static constexpr double kGap = 0.5;        // no frame for this long: from the model's again (s)

    void Reset() { have_ = false; }

    // A frame captured at t: the knuckles and the body model's shoulder, in the room. hold: it stays
    // where it is (a ray pinch is held), and goes on from there after.
    fhsmooth::V3 Update(double t, fhsmooth::V3 knuckles, fhsmooth::V3 model, double travel, double settle, bool hold) {
        using fhsmooth::Dot;
        using fhsmooth::Len;
        const double dt = t - t_;
        if (!have_ || dt > kGap || dt < 0) {
            have_ = true, at_ = model_ = model, hand_ = knuckles, t_ = t;
            return at_;
        }
        const fhsmooth::V3 moved = (knuckles - hand_) * (1 - std::exp(-dt / kHandTau)), carried = model - model_;
        hand_ = hand_ + moved, model_ = model, t_ = t;
        if (hold || dt <= 0) return at_;
        // together: the model's move, by how far the hand went the same way (at most all of it)
        const double a = Len(moved), b = Len(carried);
        if (a > 1e-9 && b > 1e-9)
            at_ = at_ + carried * (std::max(0.0, Dot(moved, carried) / (a * b)) * std::min(1.0, a / b));
        const double went = std::max(0.0, a - kStill * dt);
        at_ = at_ + (model - at_) * (1 - std::exp(-went / std::max(1e-3, travel) - dt / std::max(1e-3, settle)));
        const fhsmooth::V3 off = at_ - model;
        if (Len(off) > kLeash) at_ = model + off * (kLeash / Len(off));
        return at_;
    }

private:
    bool have_ = false;
    fhsmooth::V3 at_, model_, hand_;
    double t_ = 0;
};

}  // namespace fhray
