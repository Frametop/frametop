// Fingers can't lie inside each other. The fit places each finger on its own, so two fingers
// whose landmarks the model drew close together (one hidden behind the other, a fist seen from
// the side) end up through each other. separate() spreads them at the knuckles until their
// bones are as far apart as fingers held together are (handgeom.h's nearest_allowed). Each
// step turns the two knuckles by how much that parts the bones; fingers that have crossed, where
// no small turn parts them, are turned back toward their own sides instead.
//
// The thumb is left alone: in a pinch its tip belongs against a fingertip, and what reads the
// fitted thumb-to-finger distances must see them close.
#pragma once

#include "skeleton.h"

namespace skel {

// q: the pose's parameters (Fit::qf), changed in place: the knuckles' spread angles only. R, t:
// the palm's pose; radius: Fit::radius; limits: Params::limits. Returns how many pairs it spread.
int separate(const Shape &s, int side, const Rot &R, V3 t, double q[kParams], const double radius[21], double limits);

}   // namespace skel
