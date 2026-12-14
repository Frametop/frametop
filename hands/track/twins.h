// Two tracks on one real hand. A second track can start on a hand that is already tracked and follow it with
// views of its own. Published together, the pairing (Tracker::set_pair_sides: two hands seen at once are one left
// and one right) calls one of them the left hand: on a flag (2026-12-14) tracks 29 and 33 both followed the right
// hand for 3 s, wrists 1-5 cm apart, each seen by two cameras and read right 0.98-0.99, and the one called left was
// drawn as a mirrored hand beside the right one, was SteamVR's left controller and opened the palm menu.
// Keep both histories through the confidence gate. A single-camera track may have been here longer
// than the one the gate can actually pass. Use each track's own readings, even after pairing.
#pragma once

#include "geom.h"

#include <vector>

constexpr double kTwinApart = 0.08;   // wrist distance (m)

// Both the running score and accumulated evidence must agree on the same side for both tracks.
// The score turns first on a brief misread. A neutral reading tells us nothing.
template <class H>
bool same_hand_twice(const H &a, const H &b) {
    const bool right = a.right_score > 0.5 && b.right_score > 0.5 && a.side_evidence > 0 && b.side_evidence > 0;
    const bool left = a.right_score < 0.5 && b.right_score < 0.5 && a.side_evidence < 0 && b.side_evidence < 0;
    return (right || left) && norm(a.pts[0] - b.pts[0]) <= kTwinApart;
}

// The search can find a real second hand alongside two tracks on the first. Compare
// each eligible hand with the ones already going out. Return the id held back, if any.
template <class H>
int add_distinct_hand(std::vector<const H *> &out, const H *hand) {
    for (const H *&other : out) {
        if (!same_hand_twice(*hand, *other)) continue;
        if (hand->frames > other->frames || (hand->frames == other->frames && hand->id < other->id)) {
            const int drop = other->id;
            other = hand;
            return drop;
        }
        return hand->id;
    }
    out.push_back(hand);
    return 0;
}
