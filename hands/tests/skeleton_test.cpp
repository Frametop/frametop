// Unit tests for the skeleton fit (track/skeleton.h) on made-up hands: poses within the
// joint limits are posed with the forward kinematics, noise is added, and the fit has to give
// them back. No models, no recordings. make check (in the dev container) builds and runs it.
#include "../track/handgeom.h"
#include "../track/handmodel.h"
#include "../track/separate.h"
#include "../track/skeleton.h"

#include <chrono>
#include <cstdio>
#include <random>

using namespace skel;

namespace {

int failures = 0;
#define CHECK(c)                                                                         \
    do {                                                                                 \
        if (!(c)) std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c), ++failures;   \
    } while (0)

double lo_hi(std::mt19937 &rng, double lo, double hi) { return std::uniform_real_distribution<double>(lo, hi)(rng); }

// A random but plausible pose: angles well inside the limits, the palm somewhere in front.
void random_pose(std::mt19937 &rng, Rot &R, V3 &t, double q[kParams]) {
    R = exp_rot({lo_hi(rng, -1.5, 1.5), lo_hi(rng, -1.5, 1.5), lo_hi(rng, -1.5, 1.5)});
    t = {lo_hi(rng, -0.25, 0.25), lo_hi(rng, -0.4, 0.0), lo_hi(rng, -0.6, -0.25)};
    const double D = M_PI / 180;
    q[0] = lo_hi(rng, -30, 30) * D, q[1] = lo_hi(rng, -30, 30) * D, q[2] = lo_hi(rng, -15, 15) * D;
    q[3] = lo_hi(rng, -10, 10) * D, q[4] = lo_hi(rng, 0, 60) * D, q[5] = lo_hi(rng, 0, 70) * D;
    for (int f = 0; f < 4; ++f) {
        double *a = q + 6 + 5 * f;
        a[0] = lo_hi(rng, -15, 15) * D, a[1] = lo_hi(rng, -10, 80) * D, a[2] = lo_hi(rng, -8, 8) * D;
        a[3] = lo_hi(rng, 0, 90) * D, a[4] = lo_hi(rng, 0, 60) * D;
    }
}

}  // namespace

int main() {
    std::mt19937 rng(7);
    std::normal_distribution<double> noise(0, 1);
    const Shape s = Skeleton::canonical(1.2);

    // rotations
    for (int i = 0; i < 100; ++i) {
        const V3 w{lo_hi(rng, -2, 2), lo_hi(rng, -2, 2), lo_hi(rng, -2, 2)};
        if (norm(w) > 3.1) continue;
        const V3 back = log_rot(exp_rot(w));
        CHECK(norm(back - w) < 1e-9);
        double q[4];
        to_quat(exp_rot(w), q);
        const double a = 2 * std::atan2(std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]), std::fabs(q[3]));
        CHECK(std::fabs(a - norm(w)) < 1e-9);
    }

    // the frames: right-handed, -Z along the bone, +Y the back of the hand
    {
        Rot R;
        V3 t{0, 0, -0.4}, pts[21];
        Rot fr[21];
        double q[kParams] = {};
        for (int side : {1, -1}) {
            Skeleton::pose(s, side, R, t, q, pts, fr);
            for (int i = 0; i < 21; ++i) {
                CHECK(norm(cross(fr[i].col(1), fr[i].col(2)) - fr[i].col(0)) < 1e-9);
                if (i % 4 != 0 && i < 20 && i != 0) {
                    const int child = i + 1;
                    CHECK(dot(unit(pts[child] - pts[i]), fr[i].col(2) * -1) > 0.999);
                }
            }
            // palm down, fingers forward (-z): the back of the hand is +y; the index knuckle is
            // on the thumb's side: -x on a right hand, +x on a left one
            CHECK(fr[0].col(1)[1] > 0.99);
            CHECK(side * pts[5][0] < 0);
            // flexing a finger moves its tip toward the palm (-y)
            double qb[kParams] = {};
            qb[6 + 3] = 1.0;   // the index PIP
            V3 bent[21];
            Skeleton::pose(s, side, R, t, qb, bent, fr);
            CHECK(bent[8][1] < pts[8][1] - 0.01);
            // abduction moves the index toward the thumb
            double qa[kParams] = {};
            qa[6] = 0.3;
            Skeleton::pose(s, side, R, t, qa, bent, fr);
            CHECK(side * (bent[8][0] - pts[8][0]) < -0.005);
        }
    }

    // fits: noise-free poses come back exactly; noisy ones close to the truth
    double sl[21], sd[21];
    for (int i = 0; i < 21; ++i) sl[i] = 0.002, sd[i] = 0.007;
    for (const double sigma : {0.0, 0.002}) {
        double worst_rms = 0, sum_err = 0, sum_raw = 0, us = 0;
        int n = 0;
        for (int trial = 0; trial < 300; ++trial) {
            const int side = trial % 2 ? 1 : -1;
            Rot R0, R;
            V3 t0, t;
            double q0[kParams] = {}, q[kParams];
            random_pose(rng, R0, t0, q0);
            V3 truth[21], meas[21], fit[21];
            Rot fr[21];
            Skeleton::pose(s, side, R0, t0, q0, truth, fr);
            // noise as stereo has it: 3.5 times as much along the line of sight
            for (int i = 0; i < 21; ++i) {
                const V3 d = unit(truth[i]), e = V3{noise(rng), noise(rng), noise(rng)} * sigma;
                meas[i] = truth[i] + e + d * (2.5 * dot(e, d));
            }
            double rms = 0;
            const auto a = std::chrono::steady_clock::now();
            const double cost = Skeleton::solve(s, side, meas, sl, sd, {0, 0, 0}, nullptr, 4, R, t, q, &rms);
            us += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - a).count();
            CHECK(cost >= 0);
            Skeleton::pose(s, side, R, t, q, fit, fr);
            double err = 0, raw = 0;
            for (int i = 0; i < 21; ++i) err += norm(fit[i] - truth[i]) / 21, raw += norm(meas[i] - truth[i]) / 21;
            worst_rms = std::max(worst_rms, rms);
            sum_err += err, sum_raw += raw, ++n;
        }
        std::printf("noise %.1f mm (x3.5 in depth): fit rms worst %.2f mm; mean error to the truth: fitted %.2f mm, measured %.2f mm; "
                    "%.1f us a fit\n", sigma * 1000, worst_rms * 1000, sum_err / n * 1000, sum_raw / n * 1000, us / n);
        if (sigma == 0) CHECK(worst_rms < 0.002);
        else CHECK(sum_err < sum_raw);   // the bone lengths take noise out
    }

    // calibration: from noisy samples of one hand, the lengths settle on it
    {
        Skeleton sk;
        const Shape truth = Skeleton::canonical(1.3);
        Fit f;
        int64_t ns = 1'000'000'000;
        for (int k = 0; k < 120; ++k, ns += 66'000'000) {
            Rot R0;
            V3 t0, pts[21];
            Rot fr[21];
            double q0[kParams] = {};
            random_pose(rng, R0, t0, q0);
            for (int a = 6; a < kAngles; ++a) q0[a] *= 0.3;   // fairly open, so calibration takes it
            Skeleton::pose(truth, 1, R0, t0, q0, pts, fr);
            for (V3 &p : pts) p = p + V3{noise(rng), noise(rng), noise(rng)} * 0.0015;
            sk.update(f, pts, true, 0.95, 2, 0.0015, nullptr, {0, 0, 0}, 1.0, ns);
            CHECK(f.valid);
        }
        const Shape got = sk.shape(1, 1.0);
        double worst = 0;
        for (int b = 0; b < 20; ++b) worst = std::max(worst, std::fabs(got.len[b] - truth.len[b]));
        std::printf("calibration: settled %.2f, worst bone off %.2f mm\n", sk.calibration(1).settled(), worst * 1000);
        CHECK(sk.calibration(1).settled() >= 1);
        CHECK(worst < 0.002);
        // the left hand borrows the right's lengths until it has its own
        const Shape left = sk.shape(-1, 1.0);
        CHECK(std::fabs(left.len[5] - got.len[5]) < 1e-9);
    }

    // a left hand stuck fitted as a right one (the mirror won while its fingers were straight)
    // goes back to the model's side once its fingers curl a little: the mirror follows them only
    // by bending its own backward, and at 20 degrees it fits well enough to stay (2026-10-19,
    // before the guard: right in every frame, knuckles at -28 degrees)
    {
        Skeleton sk;
        const double D = M_PI / 180;
        const Shape truth = Skeleton::canonical(1.0);
        Rot R0 = exp_rot({0.3, 0.2, 0.1}), fr[21];
        const V3 t0{-0.12, -0.2, -0.38};
        double q0[kParams] = {};
        for (int c = 0; c < 4; ++c) q0[6 + 5 * c + 1] = 20 * D, q0[6 + 5 * c + 3] = 20 * D, q0[6 + 5 * c + 4] = 10 * D;
        V3 pts[21];
        Skeleton::pose(truth, -1, R0, t0, q0, pts, fr);
        Fit f;
        f.valid = true, f.side = 1, f.flipped = true, f.ns = 1'000'000'000;
        int64_t ns = f.ns;
        int asRight = 0;
        for (int i = 0; i < 10; ++i) {
            ns += 33'000'000;
            sk.update(f, pts, false, 0.1, 2, 0.0015, nullptr, {0, 0, 0}, 1.0, ns);
            asRight += f.side == 1;
        }
        double mcp = 0;
        for (int c = 0; c < 4; ++c) mcp += f.qf[6 + 5 * c + 1] / 4;
        std::printf("flipped left hand, curled: %d of 10 frames as right, mean knuckle bend %.0f deg\n", asRight, mcp / D);
        CHECK(asRight == 0 && f.valid && !f.flipped);
        CHECK(mcp > 15 * D);
    }

    // the elbow: behind and below a hand held in front, 2.8 palms away
    {
        const V3 wrist{0.15, -0.25, -0.35}, knuckle{0.15, -0.22, -0.43};
        const V3 e = Skeleton::elbow(wrist, knuckle, 1, 0.23, {0, 1, 0});
        std::printf("elbow for a right hand in front: %+.3f %+.3f %+.3f\n", e[0], e[1], e[2]);
        CHECK(std::fabs(norm(e - wrist) - 0.23) < 1e-6);
        CHECK(e[1] < wrist[1] && e[2] > wrist[2]);
    }

    // fingers turned into each other at the knuckles (-18: the index across the middle finger;
    // +18: the middle finger into the ring finger) are spread apart; an open hand is left alone
    {
        const Shape hand = Skeleton::canonical(1.0);
        double radius[21];
        for (int i = 0; i < 21; ++i) radius[i] = i == 0 ? 0.020 : i % 4 == 1 ? 0.012 : 0.0085;
        const Rot R0 = exp_rot({0.4, -0.3, 0.2});
        const V3 t0{0.1, -0.2, -0.4};
        for (double turn : {-18 * M_PI / 180, 0.0, 18 * M_PI / 180}) {
            double q0[kParams] = {};
            q0[kChainQ[1]] = turn, q0[kChainQ[2]] = -turn;   // the index and middle fingers' spread
            V3 pts[21];
            Rot fr[21];
            Skeleton::pose(hand, 1, R0, t0, q0, pts, fr);
            const double before = handgeom::deepest_contact(pts, radius, false).depth;
            double q1[kParams];
            Apart held;
            const int n = separate(hand, 1, R0, t0, q0, held, 0, radius, 1, q1);
            Skeleton::pose(hand, 1, R0, t0, q1, pts, fr);
            const double after = handgeom::deepest_contact(pts, radius, false).depth;
            std::printf("index and middle turned %+.0f deg: %.1f mm inside each other, %.1f after %d spreads\n", turn * 180 / M_PI,
                        before * 1000, after * 1000, n);
            if (turn != 0) CHECK(before > 0.002 && n > 0 && after < 0.001 && (held.turn[1] != 0 || held.turn[2] != 0));
            else CHECK(before == 0 && n == 0 && std::equal(q0, q0 + kParams, q1) && held.turn[1] == 0 && held.turn[2] == 0);
            // the spread is held: on later frames of the same pose it eases to the least that keeps
            // the fingers apart, a little a frame, and stays there with nothing new to do
            double q2[kParams], was[kParams], step = 0, deepest = 0;
            int again = 0;
            std::copy(q1, q1 + kParams, was);
            for (int k = 0; k < 60; ++k) {
                again += separate(hand, 1, R0, t0, q0, held, 1 / 58.0, radius, 1, q2);
                Skeleton::pose(hand, 1, R0, t0, q2, pts, fr);
                deepest = std::max(deepest, handgeom::deepest_contact(pts, radius, false).depth);
                for (int c = 1; c < 5; ++c) step = std::max(step, std::fabs(q2[kChainQ[c]] - was[kChainQ[c]]));
                if (k == 59) CHECK(std::equal(was, was + kParams, q2));
                std::copy(q2, q2 + kParams, was);
            }
            CHECK(again == 0 && deepest < 0.001 && step < 1 * M_PI / 180);
            // and let go once the fingers are apart without it
            double open[kParams] = {}, q3[kParams];
            for (int k = 0; k < 120; ++k) separate(hand, 1, R0, t0, open, held, 1 / 58.0, radius, 1, q3);
            CHECK(held.turn[1] == 0 && held.turn[2] == 0 && std::equal(open, open + kParams, q3));
        }
    }

    // two pairs: while the index and middle fingers stay crossed, the ring and little fingers
    // are measured into each other for one frame. Their turn is let go though the other pair's stays.
    {
        const Shape hand = Skeleton::canonical(1.0);
        double radius[21];
        for (int i = 0; i < 21; ++i) radius[i] = i == 0 ? 0.020 : i % 4 == 1 ? 0.012 : 0.0085;
        const Rot R0 = exp_rot({0.4, -0.3, 0.2});
        const V3 t0{0.1, -0.2, -0.4};
        double crossed[kParams] = {}, both[kParams], q[kParams];
        crossed[kChainQ[1]] = -18 * M_PI / 180, crossed[kChainQ[2]] = 18 * M_PI / 180;
        std::copy(crossed, crossed + kParams, both);
        both[kChainQ[3]] = -18 * M_PI / 180, both[kChainQ[4]] = 18 * M_PI / 180;
        Apart held;
        separate(hand, 1, R0, t0, crossed, held, 0, radius, 1, q);
        for (int k = 0; k < 30; ++k) separate(hand, 1, R0, t0, crossed, held, 1 / 58.0, radius, 1, q);
        separate(hand, 1, R0, t0, both, held, 1 / 58.0, radius, 1, q);
        const double ring = held.turn[3], little = held.turn[4];
        for (int k = 0; k < 116; ++k) separate(hand, 1, R0, t0, crossed, held, 1 / 58.0, radius, 1, q);
        std::printf("ring and little spread %+.1f and %+.1f deg for a frame, index and middle still crossed: %+.1f and %+.1f 2 s on (index %+.1f)\n",
                    ring * 180 / M_PI, little * 180 / M_PI, held.turn[3] * 180 / M_PI, held.turn[4] * 180 / M_PI, held.turn[1] * 180 / M_PI);
        CHECK((ring != 0 || little != 0) && held.turn[3] == 0 && held.turn[4] == 0);
        CHECK(held.turn[1] != 0 || held.turn[2] != 0);
        V3 pts[21];
        Rot fr[21];
        Skeleton::pose(hand, 1, R0, t0, q, pts, fr);
        CHECK(handgeom::deepest_contact(pts, radius, false).depth < 0.001);
    }

    // crossed at different bends: the index and middle fingers cross, the middle one bent 5
    // degrees further, so their bones pass each other and the gap opens by turning them further
    // across. They are turned back to their own sides, not on to their limits. And the ring and
    // little fingers, spread before that, keep their turn while those two are parted.
    {
        const Shape hand = Skeleton::canonical(1.0);
        double radius[21];
        for (int i = 0; i < 21; ++i) radius[i] = i == 0 ? 0.020 : i % 4 == 1 ? 0.012 : 0.0085;
        const Rot R0 = exp_rot({0.4, -0.3, 0.2});
        const V3 t0{0.1, -0.2, -0.4};
        const double deg = M_PI / 180;
        double outer[kParams] = {}, both[kParams], q[kParams];
        outer[kChainQ[3]] = -15 * deg, outer[kChainQ[4]] = 15 * deg;
        std::copy(outer, outer + kParams, both);
        both[kChainQ[1]] = -18 * deg, both[kChainQ[1] + 1] = both[pip_q(1)] = 20 * deg;
        both[kChainQ[2]] = 18 * deg, both[kChainQ[2] + 1] = both[pip_q(2)] = 25 * deg;
        V3 pts[21];
        Rot fr[21];
        Skeleton::pose(hand, 1, R0, t0, both, pts, fr);
        const double before = handgeom::deepest_contact(pts, radius, false).depth;
        Apart held;
        separate(hand, 1, R0, t0, outer, held, 0, radius, 1, q);
        for (int k = 0; k < 4; ++k) separate(hand, 1, R0, t0, outer, held, 1 / 58.0, radius, 1, q);
        const double ring = held.turn[3], little = held.turn[4];
        for (int k = 0; k < 65; ++k) separate(hand, 1, R0, t0, both, held, 1 / 58.0, radius, 1, q);
        Skeleton::pose(hand, 1, R0, t0, q, pts, fr);
        const double after = handgeom::deepest_contact(pts, radius, false).depth;
        std::printf("index and middle crossed, 5 deg apart in bend: %.1f mm inside each other, %.1f after (spread %+.1f and %+.1f deg); ring and little held at %+.1f and %+.1f, then %+.1f and %+.1f\n",
                    before * 1000, after * 1000, q[kChainQ[1]] / deg, q[kChainQ[2]] / deg, ring / deg, little / deg, held.turn[3] / deg, held.turn[4] / deg);
        CHECK(before > 0.005 && after < 0.001);
        CHECK(held.turn[1] > 0 && held.turn[2] < 0 && std::fabs(q[kChainQ[1]]) < 20 * deg && std::fabs(q[kChainQ[2]]) < 20 * deg);
        CHECK(ring > 3 * deg && little < -3 * deg && held.turn[3] > 0.8 * ring && held.turn[4] < 0.8 * little);
    }

    // a still hand measured with its index and middle fingers crossed, a millimetre of noise on
    // every landmark: spreading them leaves the fingertip as steady as not spreading them, and
    // the fit's own angles and speeds are the same either way
    {
        const Shape hand = Skeleton::canonical(1.0);
        const Rot R0 = exp_rot({0.4, -0.3, 0.2});
        const V3 t0{0.1, -0.2, -0.4};
        double q0[kParams] = {};
        q0[kChainQ[1]] = -18 * M_PI / 180, q0[kChainQ[2]] = 18 * M_PI / 180;
        V3 truth[21];
        Rot fr[21];
        Skeleton::pose(hand, 1, R0, t0, q0, truth, fr);
        double jitter[2], inside[2] = {0, 0};
        Fit fits[2];
        for (int on = 0; on < 2; ++on) {
            Params p;
            p.separate = on;
            Skeleton sk(p);
            Fit &f = fits[on];
            std::mt19937 rng(3);
            std::normal_distribution<double> noise(0, 0.001);
            double moved = 0;
            V3 last{};
            int64_t ns = 1'000'000'000;
            for (int k = 0; k < 200; ++k, ns += 17'241'379) {
                V3 pts[21];
                for (int i = 0; i < 21; ++i) pts[i] = truth[i] + V3{noise(rng), noise(rng), noise(rng)};
                sk.update(f, pts, true, 0.95, 2, 0.0015, nullptr, {0, 0, 0}, 1.0, ns);
                if (k > 100) moved += norm(f.pts[8] - last) / 99, inside[on] = std::max(inside[on], handgeom::deepest_contact(f.pts, f.radius, false).depth);
                last = f.pts[8];
            }
            jitter[on] = moved;
        }
        std::printf("crossed fingers, 1 mm of noise: the index tip moves %.2f mm a frame left, %.2f spread; inside each other by up to %.1f, %.1f mm\n",
                    jitter[0] * 1000, jitter[1] * 1000, inside[0] * 1000, inside[1] * 1000);
        CHECK(jitter[1] < 1.25 * jitter[0]);
        CHECK(inside[0] > 0.003 && inside[1] < 0.0015);
        CHECK(std::equal(fits[0].qf, fits[0].qf + kParams, fits[1].qf) && std::equal(fits[0].dq, fits[0].dq + kParams, fits[1].dq));
    }

    // a finger's fingertip joint follows its middle joint: fingertips measured 15 mm (sd) off in
    // depth leave the split of the bend to the prior
    {
        const Shape hand = Skeleton::canonical(1.0);
        const double D = M_PI / 180;
        const double sigma = 0.15, lambda = 0.25 / (sigma * sigma);
        const double couple[5] = {0, lambda, lambda, lambda, lambda};
        double off[2] = {};
        for (int trial = 0; trial < 200; ++trial) {
            Rot R0 = exp_rot({lo_hi(rng, -0.5, 0.5), lo_hi(rng, -0.5, 0.5), lo_hi(rng, -0.5, 0.5)}), fr[21];
            const V3 t0{lo_hi(rng, -0.2, 0.2), lo_hi(rng, -0.3, 0.0), lo_hi(rng, -0.5, -0.3)};
            double q0[kParams] = {};
            for (int c = 1; c < 5; ++c) {
                const double bend = lo_hi(rng, 10, 80) * D;
                q0[kChainQ[c] + 1] = lo_hi(rng, 0, 60) * D, q0[pip_q(c)] = bend, q0[dip_q(c)] = kCouple * bend;
            }
            V3 pts[21];
            Skeleton::pose(hand, 1, R0, t0, q0, pts, fr);
            double sl[21], sd[21];
            for (int i = 0; i < 21; ++i) sl[i] = 0.003, sd[i] = 0.015;
            for (int tip : {8, 12, 16, 20}) pts[tip] = pts[tip] + unit(pts[tip]) * (0.015 * noise(rng));
            for (int v = 0; v < 2; ++v) {
                Rot R;
                V3 t;
                double q[kParams] = {}, rms;
                CHECK(Skeleton::solve(hand, 1, pts, sl, sd, {0, 0, 0}, nullptr, 4, R, t, q, &rms, 1, nullptr, true, v ? couple : nullptr) >= 0);
                for (int c = 1; c < 5; ++c) off[v] += std::fabs(q[dip_q(c)] - q0[dip_q(c)]) / (4 * 200);
            }
        }
        std::printf("fingertips 15 mm off in depth: the fingertip joint off by a mean %.1f deg, %.1f with the prior\n", off[0] / D, off[1] / D);
        CHECK(off[1] < 0.6 * off[0]);
    }

    std::printf(failures ? "%d FAILED\n" : "skeleton tests passed\n", failures);
    return failures ? 1 : 0;
}
