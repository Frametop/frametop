// The hand model's tables: which landmarks make the palm and each chain, where a chain's angles
// sit in skel::Fit::q, and each joint's axes and limits. The skeleton fit (skeleton.cpp) solves
// with them; what reads a fitted pose (the measures in moteval.h) uses them to name its angles.
#pragma once

#include "geom.h"

#include <cmath>

namespace skel {

inline V3 cross(V3 a, V3 b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }

// The palm's landmarks (rigid), and each chain: the thumb from its CMC (1), the fingers from
// their knuckles.
inline constexpr int kPalmIds[6] = {0, 1, 5, 9, 13, 17};
inline constexpr int kChainBase[5] = {1, 5, 9, 13, 17};
inline constexpr int kChainQ[5] = {0, 6, 11, 16, 21};   // first angle in Fit::q

struct Dof {
    int joint;   // 0, 1, 2 along the chain
    int axis;    // 0 x: flexion (positive toward the palm); 1 y: abduction (positive toward the
                 // thumb's side); 2 z: twist about the bone
    double lo, hi;
};
// Angles in radians. Abduction is applied before flexion at a joint, so a bent finger keeps
// its spread.
inline constexpr double D = M_PI / 180;
inline constexpr Dof kThumb[6] = {{0, 1, -50 * D, 50 * D}, {0, 0, -50 * D, 50 * D}, {0, 2, -35 * D, 35 * D},   // CMC
                                  {1, 1, -20 * D, 20 * D}, {1, 0, -30 * D, 80 * D},                            // MCP
                                  {2, 0, -30 * D, 90 * D}};                                                    // IP
// Fingers get a little twist at the knuckle too: their flexion planes don't quite follow the
// palm's normal (in the 2026-10-03 gestures take, without it the fitted index tip sat a median
// 8 mm across the finger from the measured one).
inline constexpr Dof kFinger[4][5] = {
    {{0, 1, -25 * D, 25 * D}, {0, 0, -35 * D, 95 * D}, {0, 2, -25 * D, 25 * D}, {1, 0, -10 * D, 110 * D}, {2, 0, -20 * D, 90 * D}},
    {{0, 1, -25 * D, 25 * D}, {0, 0, -35 * D, 95 * D}, {0, 2, -25 * D, 25 * D}, {1, 0, -10 * D, 110 * D}, {2, 0, -20 * D, 90 * D}},
    {{0, 1, -25 * D, 25 * D}, {0, 0, -35 * D, 95 * D}, {0, 2, -25 * D, 25 * D}, {1, 0, -10 * D, 110 * D}, {2, 0, -20 * D, 90 * D}},
    {{0, 1, -30 * D, 30 * D}, {0, 0, -35 * D, 95 * D}, {0, 2, -25 * D, 25 * D}, {1, 0, -10 * D, 110 * D}, {2, 0, -20 * D, 90 * D}},
};

// Chain c's angles, in Fit::q's order from kChainQ[c]: the thumb's 6, a finger's 5.
inline const Dof *chain_dofs(int c, int *n) {
    *n = c == 0 ? 6 : 5;
    return c == 0 ? kThumb : kFinger[c - 1];
}

// How far a finger's fingertip joint bends for its middle joint's bend.
inline constexpr double kCouple = 2.0 / 3;

// A finger's (chain 1-4) middle and fingertip joints' flexion in Fit::q, and the thumb's last two.
inline int pip_q(int c) { return kChainQ[c] + (c == 0 ? 4 : 3); }
inline int dip_q(int c) { return kChainQ[c] + (c == 0 ? 5 : 4); }

}   // namespace skel
