// Fingers can't lie inside each other. The fit places each finger on its own, so two fingers
// whose landmarks the model drew close together (one hidden behind the other, a fist seen from
// the side) end up through each other. separate() spreads them at the knuckles until their
// bones are as far apart as fingers held together are (handgeom.h's nearest_allowed). Each
// step turns the two knuckles by how much that parts the bones; fingers that have crossed, where
// no small turn parts them, are turned back toward their own sides instead. So are bones that lie
// past each other, when following the small turn left a pair inside each other: fingers crossed at
// different bends gain from turning further across, all the way to their limits.
//
// The filter keeps its own angles: a spread written into them would read as the finger moving, and
// the next frame's filter would follow the measurement less. And the spread is held from frame to
// frame (Apart) and let go slowly, each finger's only while it stays out of the others with less:
// found afresh each frame, a millimetre of noise in the measurement changes how far the fingers
// are turned by many degrees, and a still hand's crossed fingers flicker. The price is paid when
// fingers really part: the turn they were held at rides on the filter's own move for a moment
// (hands/tracking.md, "Poses a hand can't make").
//
// The thumb is left alone: in a pinch its tip belongs against a fingertip, and what reads the
// fitted thumb-to-finger distances must see them close.
#pragma once

#include "skeleton.h"

namespace skel {

// qf: the filtered pose's parameters, left as they are; q: the same with the knuckles' spread
// angles turned. held: the hand's Fit::apart; dt: s since its last frame (0: its first). R, t: the
// palm's pose; radius: Fit::radius; limits: Params::limits. Returns how many pairs it spread.
int separate(const Shape &s, int side, const Rot &R, V3 t, const double qf[kParams], Apart &held, double dt,
             const double radius[21], double limits, double q[kParams]);

}   // namespace skel
