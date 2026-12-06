// The landmark model's hands, smoothed before they're published (Tracker::smooth): a One Euro filter on the 21
// points with one cutoff for the whole hand, from its palm's speed, so its shape stays together. Still hands are
// smoothed hard (tracking noise is a few mm a frame), fast ones barely, so they don't lag. Meta's hands have a
// filter of their own (track/questfilter.h); ft-questtune scores both on the same recordings.
#pragma once

#include "geom.h"

#include <cmath>

namespace handsmooth {

constexpr double kMinCutoff = 2.0;     // Hz, a still hand
constexpr double kBeta = 30.0;         // Hz more per m/s of palm speed
constexpr double kSpeedCutoff = 1.5;   // Hz, for the palm speed itself

inline V3 palm(const V3 *p) { return (p[0] + p[5] + p[9] + p[13] + p[17]) * 0.2; }

// One step of DT s: SMOOTH follows PTS; DPALM is the palm's filtered velocity (m/s).
inline void step(V3 smooth[21], V3 &dpalm, const V3 pts[21], double dt) {
    auto alpha = [dt](double cutoff) { return 1 / (1 + 1 / (2 * M_PI * cutoff * dt)); };
    const V3 d = (palm(pts) - palm(smooth)) * (1 / dt);
    dpalm = dpalm + (d - dpalm) * alpha(kSpeedCutoff);
    const double a = alpha(kMinCutoff + kBeta * norm(dpalm));
    for (int i = 0; i < 21; ++i) smooth[i] = smooth[i] + (pts[i] - smooth[i]) * a;
}

}  // namespace handsmooth
