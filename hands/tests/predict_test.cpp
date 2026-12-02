// Unit tests for include/fh_predict.h: a hand posed with the skeleton's forward kinematics is
// published as ft-hands publishes it (track/fitpub.h), and the pose fh_predict.h gives for a little
// later has to be the forward kinematics' own pose with the joint angles and the palm moved on.
// That holds the header's table of joints, its bending axes and its signs to the skeleton's, for
// both hands.
#include "../include/fh_predict.h"
#include "../track/fitpub.h"
#include "../track/handmodel.h"
#include "../track/skeleton.h"

#include <algorithm>
#include <cstdio>

using namespace skel;

namespace {

int failures = 0;
#define CHECK(c)                                                                         \
    do {                                                                                 \
        if (!(c)) std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c), ++failures;   \
    } while (0)

unsigned seed = 7;
double rnd(double lo, double hi) {
    seed = seed * 1664525u + 1013904223u;
    return lo + (hi - lo) * ((seed >> 8) & 0xffff) / 65535.0;
}

// A hand's pose and how it is moving.
struct Posed {
    int side = 1;
    Rot R;
    V3 t{};
    double q[kParams] = {}, dq[kParams] = {};
    V3 vel{}, angvel{};
};

// Somewhere in every joint's range, each bending joint moving at up to `rate` rad/s.
Posed random_pose(int side, double rate) {
    Posed p;
    p.side = side;
    p.R = exp_rot({rnd(-1, 1), rnd(-1, 1), rnd(-1, 1)});
    p.t = {rnd(-0.2, 0.2), rnd(-0.3, 0), rnd(-0.5, -0.3)};
    for (int c = 0; c < 5; ++c) {
        int n;
        const Dof *dofs = chain_dofs(c, &n);
        for (int d = 0; d < n; ++d) {
            p.q[kChainQ[c] + d] = rnd(dofs[d].lo + 0.3 * (dofs[d].hi - dofs[d].lo), dofs[d].hi - 0.3 * (dofs[d].hi - dofs[d].lo));
            if (dofs[d].axis == 0) p.dq[kChainQ[c] + d] = rnd(-rate, rate);
        }
    }
    return p;
}

void landmarks(const Posed &p, V3 out[21]) {
    Rot fr[21];
    Skeleton::pose(Skeleton::canonical(1.0), p.side, p.R, p.t, p.q, out, fr);
}

// The pose as the hands file carries it.
struct Published {
    fh_hand_fit_t fit;
    fh_hand_motion_t motion;
};
Published publish(const Posed &p) {
    Fit f;
    f.valid = true, f.side = p.side;
    Skeleton::pose(Skeleton::canonical(1.0), p.side, p.R, p.t, p.q, f.pts, f.frames);
    std::copy(p.q, p.q + kParams, f.qp);
    std::copy(p.dq, p.dq + kAngles, f.fast.dq);
    f.fast.vel = p.vel, f.fast.angvel = p.angvel;
    Published out;
    fitpub::fill_fit(f, 3, 1000, out.fit);
    fitpub::fill_motion(f, 3, 2, out.motion);
    return out;
}

double worst(const double a[21][3], const V3 b[21]) {
    double w = 0;
    for (int i = 0; i < 21; ++i) w = std::max(w, norm(V3{a[i][0], a[i][1], a[i][2]} - b[i]));
    return w;
}

// every motion believed in full, however slow
fhpredict::Params trusting() {
    fhpredict::Params pr;
    pr.stillSpeed = pr.stillTurn = pr.stillRate = 0, pr.maxBend = 10, pr.settle = 0;
    pr.turn = pr.bend = true;
    return pr;
}

}   // namespace

int main() {
    // the header's table of bending joints is the hand model's
    for (int k = 0; k < 15; ++k) {
        const int c = k / 3, joint = k % 3;
        int n, found = -1;
        const Dof *dofs = chain_dofs(c, &n);
        for (int d = 0; d < n; ++d)
            if (dofs[d].joint == joint && dofs[d].axis == 0) found = d;
        CHECK(found >= 0);
        const fhpredict::Flex &fl = fhpredict::kFlex[k];
        CHECK(fl.joint == kChainBase[c] + joint);
        CHECK(fl.angle == kChainQ[c] + found);
        CHECK(std::fabs(fl.lo - dofs[found].lo) < 1e-9 && std::fabs(fl.hi - dofs[found].hi) < 1e-9);
        // and where a joint twists, the twist is the angle after its flexion
        if (joint == 0) CHECK(found + 1 < n && dofs[found + 1].joint == 0 && dofs[found + 1].axis == 2);
    }

    // fingers bending on: the same as the forward kinematics with the angles moved on
    {
        double w = 0, moved = 0;
        for (int i = 0; i < 200; ++i) {
            Posed p = random_pose(i % 2 ? 1 : -1, 4);
            const Published pub = publish(p);
            const double ahead = 0.05;
            double out[21][3];
            fhpredict::Ahead(fhpredict::FromFit(pub.fit, &pub.motion), ahead, trusting(), out);
            V3 before[21], after[21];
            landmarks(p, before);
            for (int a = 0; a < kAngles; ++a) p.q[a] += p.dq[a] * ahead;
            landmarks(p, after);
            w = std::max(w, worst(out, after));
            for (int tip : {4, 8, 12, 16, 20}) moved = std::max(moved, norm(after[tip] - before[tip]));
        }
        std::printf("fingers bent on 50 ms, 200 poses of both hands: the fingertips move up to %.1f mm, the prediction is within %.3f mm\n",
                    moved * 1000, w * 1000);
        CHECK(moved > 0.01);
        CHECK(w < 2e-5);
    }

    // the palm moving and turning: the whole hand carried round its centre
    {
        double w = 0;
        for (int i = 0; i < 50; ++i) {
            Posed p = random_pose(i % 2 ? 1 : -1, 0);
            p.vel = {rnd(-1, 1), rnd(-1, 1), rnd(-1, 1)}, p.angvel = {rnd(-4, 4), rnd(-4, 4), rnd(-4, 4)};
            const Published pub = publish(p);
            const double ahead = 0.06;
            double out[21][3];
            fhpredict::Ahead(fhpredict::FromFit(pub.fit, &pub.motion), ahead, trusting(), out);
            V3 now[21], after[21];
            landmarks(p, now);
            const V3 c = (now[0] + now[5] + now[9] + now[13] + now[17]) * 0.2;
            const Rot turn = exp_rot(p.angvel * ahead);
            Posed l = p;
            l.R = turn * p.R, l.t = c + turn * (p.t - c) + p.vel * ahead;
            landmarks(l, after);
            w = std::max(w, worst(out, after));
        }
        std::printf("the palm moved and turned 60 ms on, 50 poses: the prediction is within %.3f mm\n", w * 1000);
        CHECK(w < 2e-5);
    }

    // a hand that is barely moving is left exactly where it is
    {
        Posed p = random_pose(1, 0.5);
        p.vel = {0.03, 0, 0.02}, p.angvel = {0.2, 0.1, 0};
        const Published pub = publish(p);
        double out[21][3];
        fhpredict::Ahead(fhpredict::FromFit(pub.fit, &pub.motion), 0.1, {}, out);
        V3 now[21];
        landmarks(p, now);
        CHECK(worst(out, now) < 1e-6);
    }

    // a joint is not bent past its limit, and no further than maxBend or maxAhead allow
    {
        Posed p = random_pose(1, 0);
        const int pip = pip_q(1);
        p.q[pip] = 105 * D, p.dq[pip] = 8;
        const Published pub = publish(p);
        double out[21][3];
        fhpredict::Ahead(fhpredict::FromFit(pub.fit, &pub.motion), 0.1, trusting(), out);
        V3 limit[21];
        p.q[pip] = 110 * D;
        landmarks(p, limit);
        CHECK(worst(out, limit) < 2e-5);

        Posed o = random_pose(-1, 0);
        o.q[pip] = 0.2, o.dq[pip] = 6;
        const Published opub = publish(o);
        fhpredict::Params pr = trusting();
        pr.maxBend = 0.3;
        fhpredict::Ahead(fhpredict::FromFit(opub.fit, &opub.motion), 0.5, pr, out);   // 0.12 s at most: 0.72 rad, capped at 0.3
        o.q[pip] = 0.5;
        landmarks(o, limit);
        CHECK(worst(out, limit) < 2e-5);
    }

    // a file without the motion record (version 2 or 3), or another hand's: the fingers stay, and
    // the palm moves by the skeleton filter's own velocity
    {
        Posed p = random_pose(1, 4);
        p.vel = {0.5, 0, 0};
        Published pub = publish(p);
        const float slow[3] = {0, 0.4f, 0};
        std::copy(slow, slow + 3, pub.fit.vel_head);
        V3 now[21];
        landmarks(p, now);
        for (V3 &v : now) v = v + V3{0, 0.4, 0} * 0.05;
        double out[21][3];
        fhpredict::Ahead(fhpredict::FromFit(pub.fit, nullptr), 0.05, trusting(), out);
        CHECK(worst(out, now) < 2e-5);
        pub.motion.id = 9;
        fhpredict::Ahead(fhpredict::FromFit(pub.fit, &pub.motion), 0.05, trusting(), out);
        CHECK(worst(out, now) < 2e-5);
    }

    // as it comes (Params' defaults), only the palm's velocity is carried on: every joint moves
    // alike, by Carry() seconds of it
    {
        Posed p = random_pose(-1, 4);
        p.vel = {0.2, -0.3, 0.1}, p.angvel = {2, 1, -3};
        const Published pub = publish(p);
        const fhpredict::Params pr;
        double out[21][3];
        fhpredict::Ahead(fhpredict::FromFit(pub.fit, &pub.motion), 0.06, pr, out);
        const double k = fhpredict::Carry(norm(p.vel), 0.06, pr);
        CHECK(k > 0.05 && k < 0.06);
        V3 now[21];
        landmarks(p, now);
        for (V3 &v : now) v = v + p.vel * k;
        CHECK(worst(out, now) < 2e-5);
        CHECK(fhpredict::Carry(0.04, 0.06, pr) == 0 && fhpredict::Carry(1, 1, pr) < pr.maxAhead);
        CHECK(std::fabs(fhpredict::Blend(0.04) - (1 - std::exp(-1.0))) < 1e-12);
    }

    // in another frame: predicting there is the prediction, taken there
    {
        Posed p = random_pose(-1, 4);
        p.vel = {0.3, -0.2, 0.4}, p.angvel = {1, -2, 3};
        const Published pub = publish(p);
        const Rot R = exp_rot({0.4, -1.1, 0.7});
        const V3 t{1.5, 1.2, -0.4};
        double here[21][3], there[21][3];
        fhpredict::Hand h = fhpredict::FromFit(pub.fit, &pub.motion);
        fhpredict::Ahead(h, 0.08, trusting(), here);
        const double t3[3] = {t[0], t[1], t[2]};
        fhpredict::Move(h, R.m, t3);
        fhpredict::Ahead(h, 0.08, trusting(), there);
        V3 moved[21];
        for (int i = 0; i < 21; ++i) moved[i] = R * V3{here[i][0], here[i][1], here[i][2]} + t;
        CHECK(worst(there, moved) < 1e-6);
    }

    // a motion that dies away goes less far than one that carries on, and never further than settle x speed
    {
        Posed p = random_pose(1, 0);
        p.vel = {1, 0, 0};
        const Published pub = publish(p);
        fhpredict::Params pr = trusting();
        pr.settle = 0.05, pr.maxAhead = 1;
        double out[21][3];
        fhpredict::Ahead(fhpredict::FromFit(pub.fit, &pub.motion), 1, pr, out);
        V3 now[21];
        landmarks(p, now);
        CHECK(std::fabs(out[0][0] - now[0][0] - 0.05) < 1e-4);
    }

    std::printf(failures ? "%d FAILED\n" : "predict tests passed\n", failures);
    return failures ? 1 : 0;
}
