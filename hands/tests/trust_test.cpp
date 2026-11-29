// Unit tests for what the skeleton fit believes of a measurement (track/trust.h) and for one
// view's held distance (track/monodepth.h), on made-up hands: a steady or moving hand is posed
// with the forward kinematics, one kind of wrong measurement is put in for a few frames, and the
// published pose has to stay near the truth, and still follow a finger that really moves.
#include "../track/handmodel.h"
#include "../track/skeleton.h"
#include "../track/trust.h"

#include <cstdio>
#include <functional>

using namespace skel;

namespace {

int failures = 0;
#define CHECK(c)                                                                         \
    do {                                                                                 \
        if (!(c)) std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c), ++failures;   \
    } while (0)

const V3 kCamL{-0.03, 0, 0}, kCamR{0.03, 0, 0};

// A right hand in front of the head, palm down, fingers forward and a little curled.
void truth(double curl, V3 pts[21]) {
    const Shape s = Skeleton::canonical(1.0);
    double q[kParams] = {};
    for (int c = 1; c < 5; ++c) q[kChainQ[c] + 1] = curl, q[pip_q(c)] = curl, q[dip_q(c)] = curl * 2 / 3;
    Rot fr[21];
    Skeleton::pose(s, 1, exp_rot({0.5, 0.2, 0.1}), {0.05, -0.2, -0.4}, q, pts, fr);
}

Obs stereo(const V3 pts[21], int64_t ns) {
    Obs o;
    std::copy(pts, pts + 21, o.pts);
    for (double &r : o.res_pt) r = 0.001;
    o.right = 1, o.right_score = 0.95, o.nviews = 2, o.residual = 0.001, o.eye = {0, 0, 0}, o.t_ns = ns;
    o.cams[0] = kCamL, o.cams[1] = kCamR, o.ncams = 2;
    return o;
}

// Runs `frames` frames of a hand whose curl is curl(i), with spoil(i, o) changing frames' measurements,
// and returns the furthest the published landmark `watch` gets from the truth in the frames from `from`.
double run(const Params &p, int frames, int from, int watch, const std::function<double(int)> &curl,
           const std::function<void(int, Obs &)> &spoil) {
    Skeleton sk(p);
    Fit f;
    double worst = 0;
    for (int i = 0; i < frames; ++i) {
        V3 pts[21];
        truth(curl(i), pts);
        Obs o = stereo(pts, 1'000'000'000 + int64_t(i) * 17'000'000);
        spoil(i, o);
        sk.update(f, o);
        CHECK(f.valid);
        if (i >= from) worst = std::max(worst, norm(f.pts[watch] - pts[watch]));
    }
    return worst;
}

}   // namespace

int main() {
    const double D = M_PI / 180;
    const auto steady = [&](int) { return 20 * D; };
    Params off;
    off.doubt_collided = off.doubt_depth = off.doubt_hidden = 0, off.mono_hold = 0;

    // hidden: from the thumb's side and in the fingers' plane, the far fingers are behind the
    // near ones; from above the hand, nothing is
    {
        V3 pts[21];
        truth(0, pts);
        double radius[21];
        for (int i = 0; i < 21; ++i) radius[i] = i == 0 ? 0.020 : i % 4 == 1 ? 0.012 : 0.0085;
        const V3 across = unit(pts[5] - pts[17]), up = unit(cross(pts[9] - pts[0], across));
        const uint32_t side = hidden_from(pts[10] + across * 0.4, pts, radius);
        const uint32_t above = hidden_from(pts[9] + up * 0.4, pts, radius), below = hidden_from(pts[9] - up * 0.4, pts, radius);
        std::printf("hidden from the side %05x, from above %05x, from below %05x\n", side, above, below);
        CHECK(side >> 14 & 1 && side >> 18 & 1);   // the ring's and little finger's middle joints
        CHECK(!(side >> 6 & 1) && !(side >> 7 & 1));   // the index, nearest the camera
        CHECK(above == 0 && below == 0);
    }

    // a view goes for three frames and the one left puts the hand 15% further off: held, with
    // the hold on (it is off as shipped: Params::mono_hold)
    {
        Params hold;
        hold.mono_hold = 3;
        const auto one_view = [](int i, Obs &o) {
            if (i < 20 || i >= 23) return;
            for (V3 &p : o.pts) p = kCamL + (p - kCamL) * 1.15;
            for (double &r : o.res_pt) r = -1;
            o.nviews = 1, o.residual = -1, o.eye = kCamL, o.ncams = 1;
        };
        const double held = run(hold, 30, 20, 9, steady, one_view), taken = run(off, 30, 20, 9, steady, one_view);
        std::printf("a view lost for 3 frames, 15%% off in depth: the middle knuckle's worst %.1f mm (as measured: %.1f)\n",
                    held * 1000, taken * 1000);
        CHECK(held < 0.006 && taken > 0.03);
    }

    // the index fingertip 4 cm off along its line of sight for two frames
    {
        const auto tip = [](int i, Obs &o) {
            if (i == 20 || i == 21) o.pts[8] = o.pts[8] + unit(o.pts[8]) * 0.04, o.res_pt[8] = 0.002;
        };
        const double doubted = run({}, 30, 20, 8, steady, tip), believed = run(off, 30, 20, 8, steady, tip);
        std::printf("the index tip 4 cm off in depth for 2 frames: its worst %.1f mm (believed: %.1f)\n", doubted * 1000, believed * 1000);
        CHECK(doubted < 0.006 && doubted < 0.5 * believed);
    }

    // the index drawn on the middle finger for two frames
    {
        const auto onto = [](int i, Obs &o) {
            if (i == 20 || i == 21)
                for (int k = 6; k <= 8; ++k) o.pts[k] = o.pts[k + 4];
        };
        const double doubted = run({}, 30, 20, 8, steady, onto), believed = run(off, 30, 20, 8, steady, onto);
        std::printf("the index drawn on the middle finger for 2 frames: its tip's worst %.1f mm (believed: %.1f)\n", doubted * 1000,
                    believed * 1000);
        CHECK(doubted < 0.008 && doubted < 0.5 * believed);
    }

    // fingers that really curl fast (0 to 80 degrees in 0.2 s) are followed as well as before
    {
        const auto curl = [&](int i) { return std::clamp((i - 20) / 12.0, 0.0, 1.0) * 80 * D; };
        const auto clean = [](int, Obs &) {};
        const double with = run({}, 40, 20, 8, curl, clean), without = run(off, 40, 20, 8, curl, clean);
        std::printf("fingers curling 80 degrees in 0.2 s: the index tip's worst lag %.1f mm (without doubt: %.1f)\n", with * 1000,
                    without * 1000);
        CHECK(with < without + 0.003);
    }

    std::printf(failures ? "%d FAILED\n" : "trust tests passed\n", failures);
    return failures ? 1 : 0;
}
