// How fast a hand's published pose is moving, for carrying it on to a later time
// (include/fh_predict.h).
//
// The skeleton's filter has speeds of its own (Fit::vel, angvel, dq), but they are there to open
// and close its cutoffs: smoothed at 1.5 Hz they trail a hand that starts or stops by a tenth of a
// second, and a prediction made with them is still catching up. These follow the filtered pose
// itself, frame to frame, with a short time constant. On the lit and probe-moves recordings
// (ft-fitreplay), the palm predicted 60 ms ahead of a moving hand was a median 14.8 and 16.5 mm
// from where it then was with the filter's speed, and 13.6 and 13.6 mm with this one at 40 ms
// (unpredicted: 16.7 and 24.9), with a resting hand as still as before. Shorter (10 ms) gained
// another millimetre on one recording and made a slowly moving hand's fingertip half as rough again.
#pragma once

#include "geom.h"

#include <cmath>

namespace skel {

struct Rates {
    V3 vel{}, angvel{};   // the palm centre's velocity (m/s) and the palm's angular velocity (rad/s), head frame
    double dq[26]{};      // each joint angle's rate, rad/s (Fit::qf's first 26)
};

// The pose moved by `moved` (m), turned by the rotation vector `turned` (rad, head frame) and its
// angles went from q0 to q1 in dt s: r follows with time constant tau (s).
inline void follow(Rates &r, V3 moved, V3 turned, const double *q0, const double *q1, double dt, double tau) {
    const double a = tau > 0 ? 1 - std::exp(-dt / tau) : 1;
    r.vel = r.vel + (moved * (1 / dt) - r.vel) * a;
    r.angvel = r.angvel + (turned * (1 / dt) - r.angvel) * a;
    for (int k = 0; k < 26; ++k) r.dq[k] += ((q1[k] - q0[k]) / dt - r.dq[k]) * a;
}

}   // namespace skel
