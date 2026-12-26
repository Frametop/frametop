// Which of a camera's frames joins a frame set taken at another camera's moment, for upper
// cameras that have fallen out of step with the side pair (hands/camsync.py).
//
// In step, the upper pair takes its frames within a few ms of the side pair's, and ft-hands
// waits for them (track/main.cpp). Once XRService restarts its cameras while it runs, the uppers
// may come back out of step for good: their frames then land at any moment between the sides'.
// ft-hands used to drop them and track with the side pair alone. Now it takes, for each set, an
// upper frame captured within --upper-slack of the side pair's (HANDS_UPPER_SLACK_MS), and lets
// the set go without one otherwise. The tracker's views in a camera with no frame in a set wait
// for its next one (Tracker::step), as the colour cameras' do. UmeFrame groups its frames the same
// way (frames within 4 ms are one moment, and a set goes partial after 20 ms).
//
// Header only and pure: hands/tests/frameset_test.cpp feeds it made-up capture times.
#pragma once

#include <cstdint>
#include <vector>

namespace frameset {

struct Shot {
    uint64_t n;            // the frame's number in its ring
    uint64_t capture_ns;
};

// The shot nearest the set's moment (its frames taken t0 to t1), if it was captured within
// slack of that span; 0 otherwise.
inline uint64_t nearest(const std::vector<Shot> &shots, uint64_t t0, uint64_t t1, uint64_t slack) {
    uint64_t best = 0, best_gap = UINT64_MAX;
    for (const Shot &s : shots) {
        const uint64_t gap = s.capture_ns < t0 ? t0 - s.capture_ns : s.capture_ns > t1 ? s.capture_ns - t1 : 0;
        if (gap <= slack && gap < best_gap) best = s.n, best_gap = gap;
    }
    return best;
}

// Whether a camera whose last two frames were captured at prev and last can still deliver one
// captured by t1 + slack: its next frame comes about one period after the last. With no period
// to go by (one frame, or a gap of over 100 ms: a stall) it can't be told, and nothing is waited for.
inline bool may_come(uint64_t prev, uint64_t last, uint64_t t1, uint64_t slack) {
    if (!prev || last <= prev || last - prev > 100'000'000) return false;
    return last + (last - prev) <= t1 + slack;
}

// Whether a frame was taken at the set's moment (its frames taken t0 to t1): the 3 ms every camera
// of a recorded set keeps to.
inline bool meets(uint64_t capture_ns, uint64_t t0, uint64_t t1) {
    return capture_ns + 3'000'000 >= t1 && capture_ns <= t0 + 3'000'000;
}

// Which sets a recording keeps: whole ones (all the cameras met), at most one a period (0: all of
// them). A set that isn't whole never uses up the period's turn: with the sides at 60 fps and the
// uppers at 30 (hands/handsrate.py), whole and partial sets alternate, and it would each time.
struct Pace {
    uint64_t period_ns = 0;
    uint64_t next_ns = 0;
    bool take(uint64_t t, bool whole) {
        if (!whole || (period_ns && t < next_ns)) return false;
        if (period_ns) next_ns = t + period_ns - (period_ns > 5'000'000 ? 5'000'000 : 0);
        return true;
    }
};

}  // namespace frameset
