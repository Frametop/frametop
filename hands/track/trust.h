// How far to believe each of a hand's measured landmarks this frame, from what the fitted hand was
// doing a frame ago: the landmark model draws every landmark every frame, seen or not, and the
// ones it guesses (a finger behind another, a fingertip matched wrong between the views) are
// where the published hand went wrong (frame-hands notes/flags-report.md: wrong finger layout,
// depth jumps, hidden index and thumb). Three signs, none of which is motion alone, since a finger
// really can move 5 cm between frames:
//   hidden    the landmark is behind another finger or the palm from a camera, in the pose the
//             hand was expected to have and in the measured one both;
//   collided  the measured finger lies inside another finger, and it is the one that jumped there;
//   depth     the landmark jumped along its line of sight with next to no move across it, on its
//             own (the palm's move taken out): stereo's failure, not a finger's motion.
// A doubted landmark gets wider standard deviations in the fit, and its chain moves the pose
// filter less, so the finger carries on from where it was. Doubt from a jump lets go after
// kDoubtS: a finger that stays where it jumped to was right. Hidden landmarks are always marked
// (Trust::hidden: against the labels of the lit and probe-moves recordings, 9 in 10 of the marks
// are right and 6 in 10 of the labels' hidden landmarks are marked), and doubted only as far as
// Doubt::hidden says.
#pragma once

#include "geom.h"

#include <cstdint>

namespace skel {

struct Obs;

constexpr double kDoubtS = 0.12;   // s a jump is doubted for at most

struct Trust {
    double grow_l[21]{}, grow_d[21]{};   // m to add (in quadrature) to each landmark's sigmas: across, in depth
    double chain[5] = {1, 1, 1, 1, 1};   // how much each chain's fit moves the pose filter, 0..1
    uint32_t hidden = 0;                 // bit per landmark: hidden from a camera
    uint32_t hidden_all = 0;             // ... from every camera
    uint32_t doubted = 0;                // ... collided or jumped in depth
};

// The landmarks a camera at `cam` can't see with the hand in pose p: behind a finger's bone or the
// palm (radius: Fit::radius). Bit per landmark.
uint32_t hidden_from(V3 cam, const V3 p[21], const double radius[21]);

// How much each sign counts against a landmark, 0 (not at all) to 1.
struct Doubt {
    double hidden = 0, collided = 1, depth = 1;
};

// o: this frame's measurement. expected: where the fitted hand should be now (last frame's
// filtered pose, moved on by its speeds). doubt_s: per landmark, how long it has been doubted for
// a jump, kept across frames by the caller (zeroed when the hand is new); dt: s since last frame.
Trust judge(const Obs &o, const V3 expected[21], const double radius[21], double doubt_s[21], double dt, const Doubt &w = {});

}   // namespace skel
