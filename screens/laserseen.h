// Whose laser was last on a panel: the left hand's, the right hand's, or another one (a controller's).
// "Grab that"'s halo (vr.cpp's UpdateTargetGlow) waits while a laser points at the panel, but not for the
// ray of the hand making the gesture: an open hand held out raises that ray onto the very panel it aims at.
// The 3D mouse's and the gaze's pointer never holds it back: it sits on a panel all the time (vr.cpp's
// FromLaser). Pure, so screens/tests/handinput_test.cpp checks it without OpenVR.
#pragma once

#include <cstdint>

namespace laserseen {

enum Source { kLeft, kRight, kOther, kSources };   // (kLeft and kRight are the hands' sides, 0 and 1)
constexpr int64_t kHoldMs = 400;   // on it this recently: on it

struct Seen {
    int64_t ms[kSources] = {INT64_MIN / 2, INT64_MIN / 2, INT64_MIN / 2};
    uint32_t device[kSources] = {~0u, ~0u, ~0u};   // (for the log)
    void Note(Source s, uint32_t d, int64_t now) { ms[s] = now, device[s] = d; }
};

// The pointer device's laser, by whose ray it is (the pointer helper's "ray L R", one at most): that
// hand's, or nobody's in particular.
inline Source RaySource(bool left, bool right) { return left == right ? kOther : left ? kLeft : kRight; }

// Which laser holds the halo back now (-1: none): any but a gesturing hand's own.
inline int Holding(const Seen &seen, const bool gesturing[2], int64_t now) {
    for (int s = 0; s < kSources; ++s)
        if (now - seen.ms[s] < kHoldMs && (s == kOther || !gesturing[s])) return s;
    return -1;
}

}  // namespace laserseen
