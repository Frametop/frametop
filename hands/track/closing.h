// A pinch about to happen: the thumb and the fingertip closing fast enough to meet within a moment
// (PinchParams::early_s, track/pinch.h).
//
// The pinch detector waits for the distance to come under begin_m, so a press is seen a frame or
// two after the fingers set out to meet, and a quick tap that the model reads a few millimetres
// short of begin_m isn't seen at all. This reads the closing itself: fingers already near, the
// distance falling at every step of a short window, fast enough to be under begin_m within the
// lead. It is the one place the tracker acts on where a hand is going rather than where it is, and
// only for this: a closing pinch is short and ends in a known place, which a hand's other motions
// don't (include/fh_predict.h).
#pragma once

#include <cstdint>

namespace closing {

struct Params {
    double lead_s = 0;       // the pinch begins this long before the distance would reach begin_m (0: never early)
    double max_m = 0.030;    // only from nearer than this
    double min_rate = 0.25;  // m/s: and only closing at least this fast
    double win_s = 0.04;     // the closing speed is taken over this long
};

// recent: the hand's earlier distances, oldest first (each with t_ns and d, m); d: the distance now,
// at t_ns. True when the fingers are about to meet.
template <class Samples>
bool meets(const Samples &recent, int64_t t_ns, double d, double begin_m, const Params &p) {
    if (p.lead_s <= 0 || d >= p.max_m) return false;
    double from = -1, later = d;
    int64_t from_ns = 0;
    for (auto it = recent.rbegin(); it != recent.rend(); ++it) {
        if ((t_ns - it->t_ns) / 1e9 > p.win_s + 1e-3) break;
        if (it->d <= later) return false;   // it paused or opened inside the window: not one closing motion
        later = from = it->d, from_ns = it->t_ns;
    }
    if (from < 0 || t_ns <= from_ns) return false;
    const double rate = (d - from) / ((t_ns - from_ns) / 1e9);
    return rate <= -p.min_rate && d + rate * p.lead_s < begin_m;
}

}   // namespace closing
