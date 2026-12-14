// Two tracks on one real hand. A second track can start on a hand that is already tracked and follow it with
// views of its own. Published together, the pairing (Tracker::set_pair_sides: two hands seen at once are one left
// and one right) calls one of them the left hand: on a flag (2026-12-14) tracks 29 and 33 both followed the right
// hand for 3 s, wrists 1-5 cm apart, each seen by two cameras and read right 0.98-0.99, and the one called left was
// drawn as a mirrored hand beside the right one, was SteamVR's left controller and opened the palm menu.
// Two real hands are never the same side with their wrists within kTwinApart of each other, and two hands crossing
// keep their own sides, so two like that are one hand, and only one of them is published (Tracker::step). Which
// one is told here: the one Tracker::published would pass on (with Meta's model leading, only its own hands), else
// the one tracked longer, else the lower id.
#pragma once

#include "geom.h"

// What the choice reads of a hand (tracker.h's Hand)
struct TwinHand {
    int id = 0;
    int frames = 0;          // steps it has been seen (Hand::frames)
    bool right = false;      // its side by its own readings, the model's running right_score (Hand::right() unpaired)
    double evidence = 0;     // Hand::side_evidence, the log-odds of a right hand from every reading
    V3 wrist{};              // Hand::pts[0], head frame (m)
    bool published = true;   // Tracker::published passes it on
};

// Wrists this near (m), both hands the same side: one hand.
constexpr double kTwinApart = 0.08;

// A and B, the two hands seen this step: the id of the one not to publish, or 0 when they are two hands. The same
// side by both readings: a real hand misread for a moment turns its running right_score before its evidence.
inline int unpublished_twin(const TwinHand &a, const TwinHand &b) {
    if (a.right != b.right || !(a.evidence * b.evidence > 0) || !(norm(a.wrist - b.wrist) <= kTwinApart)) return 0;
    if (a.published != b.published) return a.published ? b.id : a.id;
    if (a.frames != b.frames) return a.frames > b.frames ? b.id : a.id;
    return a.id < b.id ? b.id : a.id;
}
