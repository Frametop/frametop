// fh_predict - where a tracked hand will be a little later.
//
// The hands file's skeleton is the hand when the cameras took their frames: 30-60 ms old by the
// time anything drawn from it is on the displays, more for a reader that polls. A reader that
// only shows that pose is always behind the hand. The file also says how the pose is moving
// (fh_hand_motion_t, version 4): the palm's velocity and angular velocity and how fast each joint
// angle is changing. Ahead() carries the pose on along that motion for a given time.
//
// It is a query, not a filter: the reader keeps the pose it was given and asks for it at whatever
// time it draws for, as often as it likes. Prediction amplifies noise and overshoots a hand that
// stops, so a motion fades out when it is slow (a still hand is not moved at all), the time ahead
// is capped, and a motion is taken to die away rather than carry on (Params). What decides
// something (a press, a pinch) should read the pose as given, not a predicted one.
//
// What is carried on, by default, is the palm's velocity alone: every joint moves with the palm.
// The palm's turning (Params::turn) and each finger joint bending on about its own axis
// (Params::bend) are here and tested against the skeleton's own kinematics, and are off: on the
// recordings they did not bring the fingertips nearer where they then were. A finger's motion is
// short and reverses (a tap is down and up again within 200-300 ms), so by the time its rate is
// known and 60 ms have passed it is often doing something else; a palm has the arm's inertia
// behind it. The numbers: hands/tracking.md, "Prediction".
//
// A Hand is in whatever frame its numbers are in. FromFit() gives the head frame at capture time,
// whose palm velocities include the head's own motion; a reader that works in the room turns the
// Hand into the room with Move() and puts in the palm velocity it measured there (Blend() follows
// one as ft-hands follows its own), or keeps its own points and asks Carry() how far to move them.
//
// Header-only C++17, no dependencies beyond fh_hands.h.
#pragma once

#include <algorithm>
#include <cmath>

extern "C" {
#include "fh_hands.h"
}

namespace fhpredict {

struct Params {
    double maxAhead = 0.12;     // s: never further ahead than this
    double stillSpeed = 0.05;   // m/s: under this the palm's velocity is noise; it counts in full at twice this
    double stillTurn = 0.5;     // rad/s: likewise for the palm's turning
    double stillRate = 1.5;     // rad/s: likewise for a joint's bending
    double maxBend = 0.5;       // rad: the most a joint is bent on by
    double settle = 0.3;        // s: a motion dies away with this time constant (0: it carries on)
    bool turn = false;          // the palm's turning carries the hand round
    bool bend = false;          // the finger joints bend on
};

// The time constant ft-hands follows the pose's rates with (hands/track/rates.h), s: for a reader
// that follows a velocity of its own from the poses it is given.
inline constexpr double kRateTau = 0.04;
// How far a rate followed with time constant tau moves toward a new measurement dt s after the last.
inline double Blend(double dt, double tau = kRateTau) { return tau > 0 ? 1 - std::exp(-dt / tau) : 1; }

// A joint that bends, in a skeleton's numbers: the joint, its flexion angle among
// fh_hand_fit_t::angles, and that angle's limits (rad; as hands/track/handmodel.h).
struct Flex {
    int joint, angle;
    double lo, hi;
};
inline constexpr double kDeg = 3.14159265358979323846 / 180;
inline constexpr Flex kFlex[15] = {
    {1, 1, -50 * kDeg, 50 * kDeg},    {2, 4, -30 * kDeg, 80 * kDeg},     {3, 5, -30 * kDeg, 90 * kDeg},      // thumb: CMC, MCP, IP
    {5, 7, -35 * kDeg, 95 * kDeg},    {6, 9, -10 * kDeg, 110 * kDeg},    {7, 10, -20 * kDeg, 90 * kDeg},     // index: MCP, PIP, DIP
    {9, 12, -35 * kDeg, 95 * kDeg},   {10, 14, -10 * kDeg, 110 * kDeg},  {11, 15, -20 * kDeg, 90 * kDeg},    // middle
    {13, 17, -35 * kDeg, 95 * kDeg},  {14, 19, -10 * kDeg, 110 * kDeg},  {15, 20, -20 * kDeg, 90 * kDeg},    // ring
    {17, 22, -35 * kDeg, 95 * kDeg},  {18, 24, -10 * kDeg, 110 * kDeg},  {19, 25, -20 * kDeg, 90 * kDeg}};   // little

struct Hand {
    double p[21][3] = {};      // the joints
    double flex[15][3] = {};   // per kFlex entry: the unit axis its finger turns about, past that joint, as it bends toward the palm
    double vel[3] = {};        // the palm centre's velocity
    double angvel[3] = {};     // the palm's angular velocity
    double angle[15] = {};     // per kFlex entry: its angle now
    double rate[15] = {};      // ... and how fast it is changing (zero without fh_hand_motion_t)
};

// v turned about the unit axis by angle (Rodrigues).
inline void Turn(const double axis[3], double angle, double v[3]) {
    const double c = std::cos(angle), s = std::sin(angle);
    const double d = axis[0] * v[0] + axis[1] * v[1] + axis[2] * v[2];
    const double x[3] = {axis[1] * v[2] - axis[2] * v[1], axis[2] * v[0] - axis[0] * v[2], axis[0] * v[1] - axis[1] * v[0]};
    for (int i = 0; i < 3; ++i) v[i] = v[i] * c + x[i] * s + axis[i] * d * (1 - c);
}

// A published skeleton as a Hand, in the head frame at capture time. motion: the hand's version 4
// record, or null (a version 2 or 3 file): then the palm's motion is the skeleton filter's slower
// one (vel_head, angvel_head) and the fingers aren't bent on.
inline Hand FromFit(const fh_hand_fit_t &f, const fh_hand_motion_t *motion) {
    Hand h;
    for (int j = 0; j < 21; ++j)
        for (int i = 0; i < 3; ++i) h.p[j][i] = f.joints[j].p[i];
    const bool moving = motion && (motion->flags & FH_MOTION_VALID) && motion->id == f.id;
    for (int i = 0; i < 3; ++i) h.vel[i] = moving ? motion->vel[i] : f.vel_head[i], h.angvel[i] = moving ? motion->angvel[i] : f.angvel_head[i];
    const double side = f.flags & FH_FIT_RIGHT ? 1 : -1;
    for (int k = 0; k < 15; ++k) {
        const Flex &fl = kFlex[k];
        h.angle[k] = f.angles[fl.angle];
        h.rate[k] = moving ? motion->angle_rate[fl.angle] : 0;
        // The joint's frame has -Z along its bone and +Y out of the back of the hand: bending
        // toward the palm turns the bone about -X. A finger's knuckle and the thumb's first joint
        // twist about the bone after they bend (the angle after the flexion in `angles`), which
        // turns the frame's X away from the axis the joint bent about.
        const float *q = f.joints[fl.joint].q;
        const double x = q[0], y = q[1], z = q[2], w = q[3];
        const double X[3] = {1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w)};
        const double Y[3] = {2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w)};
        const double twist = k % 3 == 0 ? side * f.angles[fl.angle + 1] : 0;
        for (int i = 0; i < 3; ++i) h.flex[k][i] = -X[i] * std::cos(twist) + Y[i] * std::sin(twist);
    }
    return h;
}

// The Hand in another frame: a point x there is R x + t (R a rotation, row-major). Positions are
// moved; axes and velocities are turned. The velocities are still the motion in the old frame:
// a reader that knows the hand's motion in the new one puts that in (vel, angvel).
inline void Move(Hand &h, const double R[3][3], const double t[3]) {
    auto turn = [&](double v[3]) {
        const double a[3] = {v[0], v[1], v[2]};
        for (int i = 0; i < 3; ++i) v[i] = R[i][0] * a[0] + R[i][1] * a[1] + R[i][2] * a[2];
    };
    for (auto &p : h.p) {
        turn(p);
        for (int i = 0; i < 3; ++i) p[i] += t[i];
    }
    for (auto &a : h.flex) turn(a);
    turn(h.vel), turn(h.angvel);
}

// How much of a motion at `speed` is believed: none under `still`, all of it from twice that.
inline double Gain(double speed, double still) { return still > 0 ? std::clamp((speed - still) / still, 0.0, 1.0) : 1.0; }

// The time a motion is carried on for the pose `ahead` seconds later: capped, and dying away.
inline double Lead(double ahead, const Params &pr) {
    const double a = std::clamp(ahead, 0.0, std::max(pr.maxAhead, 0.0));
    return pr.settle > 0 ? pr.settle * (1 - std::exp(-a / pr.settle)) : a;
}

// How many seconds of its velocity a palm moving at `speed` (m/s) is carried on: Lead(), times how
// far that speed is believed. For a reader that keeps points of its own and moves them all with
// the palm.
inline double Carry(double speed, double ahead, const Params &pr) { return Gain(speed, pr.stillSpeed) * Lead(ahead, pr); }

// The palm's centre: the wrist and the four knuckles.
inline void Palm(const double p[21][3], double out[3]) {
    for (int i = 0; i < 3; ++i) out[i] = (p[0][i] + p[5][i] + p[9][i] + p[13][i] + p[17][i]) / 5;
}

// The joints `ahead` seconds after the Hand's own time (negative or zero: as they are).
inline void Ahead(const Hand &h, double ahead, const Params &pr, double out[21][3]) {
    for (int j = 0; j < 21; ++j)
        for (int i = 0; i < 3; ++i) out[j][i] = h.p[j][i];
    const double a = Lead(ahead, pr);
    if (a <= 0) return;

    // each finger bends on, from its fingertip joint inward: a joint turns what lies past it
    // about its own axis, and joints nearer the palm then carry the whole of it
    if (pr.bend) {
        const double cap = std::max(pr.maxBend, 0.0);
        for (int k = 14; k >= 0; --k) {
            const Flex &fl = kFlex[k];
            const double want = std::clamp(Gain(std::fabs(h.rate[k]), pr.stillRate) * h.rate[k] * a, -cap, cap);
            // not past the joint's limits (a joint already past one stays where it is)
            const double now = std::clamp(h.angle[k], fl.lo, fl.hi), by = std::clamp(now + want, fl.lo, fl.hi) - now;
            if (by == 0) continue;
            const int tip = fl.joint - fl.joint % 4 + (fl.joint % 4 ? 4 : 0);   // the finger's last joint
            for (int j = fl.joint + 1; j <= tip; ++j) {
                double v[3] = {out[j][0] - out[fl.joint][0], out[j][1] - out[fl.joint][1], out[j][2] - out[fl.joint][2]};
                Turn(h.flex[k], by, v);
                for (int i = 0; i < 3; ++i) out[j][i] = out[fl.joint][i] + v[i];
            }
        }
    }

    // the palm, a rigid body: turned about its centre, then moved
    double c[3];
    Palm(h.p, c);
    const double speed = std::sqrt(h.vel[0] * h.vel[0] + h.vel[1] * h.vel[1] + h.vel[2] * h.vel[2]);
    const double turning = std::sqrt(h.angvel[0] * h.angvel[0] + h.angvel[1] * h.angvel[1] + h.angvel[2] * h.angvel[2]);
    const double kv = Gain(speed, pr.stillSpeed) * a, kw = pr.turn ? Gain(turning, pr.stillTurn) * a : 0;
    const double axis[3] = {turning > 1e-9 ? h.angvel[0] / turning : 0, turning > 1e-9 ? h.angvel[1] / turning : 0,
                            turning > 1e-9 ? h.angvel[2] / turning : 1};
    for (int j = 0; j < 21; ++j) {
        double v[3] = {out[j][0] - c[0], out[j][1] - c[1], out[j][2] - c[2]};
        if (kw > 0) Turn(axis, turning * kw, v);
        for (int i = 0; i < 3; ++i) out[j][i] = c[i] + v[i] + h.vel[i] * kv;
    }
}

}   // namespace fhpredict
