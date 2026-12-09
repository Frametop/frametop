// Unit tests for track/pubgate.h: which tracked hands ft-hands passes on. Made-up hands (a palm
// placed in the head frame) at 30 frames a second: a hand two cameras see is passed on once
// confirmed; one only one camera has seen, a jump, an out-of-reach palm and a wrong-sized hand
// are left out, and a hand comes back once it has settled.
#include "../track/pubgate.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace {

int failures = 0;
#define CHECK(c)                                                                         \
    do {                                                                                 \
        if (!(c)) std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c), ++failures;   \
    } while (0)

struct Fit {
    bool valid = false;
    V3 pts[21]{};
};

// The parts of tracker.h's Hand the gate reads.
struct FakeHand {
    int id = 1;
    double scale = 1.0;
    int nviews = 2;
    Fit fit;
    V3 smooth[21]{};
    void at(V3 palm) {
        for (V3 &p : smooth) p = palm;
    }
};

constexpr int64_t kFrame = 33'333'333;   // 30 Hz

// One step with these hands; true if `h` was passed on.
bool step(PubGate &g, int64_t t, const std::vector<const FakeHand *> &hands, const FakeHand &h) {
    for (const FakeHand *p : g.filter(hands, t))
        if (p == &h) return true;
    return false;
}

const V3 kFront{0.0, -0.25, -0.40};   // in front of the chest, within reach

void ConfirmedStereoHandPasses() {
    PubGate g;
    FakeHand h;
    h.at(kFront);
    int64_t t = 0;
    CHECK(!step(g, t, {&h}, h));                       // new
    for (int i = 0; i < 3; ++i) CHECK(!step(g, t += kFrame, {&h}, h));   // the third is a hair under 0.10 s
    CHECK(step(g, t += kFrame, {&h}, h));
    CHECK(step(g, t += kFrame, {&h}, h));
}

void MonoGhostNeverPasses() {
    PubGate g;
    FakeHand h;
    h.nviews = 1;
    h.at(kFront);
    int64_t t = 0;
    for (int i = 0; i < 20; ++i) CHECK(!step(g, t += kFrame, {&h}, h));
    h.nviews = 2;   // a second camera finds it: now it's known
    CHECK(step(g, t += kFrame, {&h}, h));
    h.nviews = 1;   // and keeps it while one camera follows it
    CHECK(step(g, t += kFrame, {&h}, h));
}

void SmoothMotionPassesTeleportDoesNot() {
    PubGate g;
    FakeHand h;
    V3 p = kFront;
    int64_t t = 0;
    for (int i = 0; i < 10; ++i) {   // 1.5 m/s sideways: 5 cm a frame, on its course
        h.at(p);
        const bool passed = step(g, t += kFrame, {&h}, h);
        if (i >= 4) CHECK(passed);
        p[0] += 0.05;
    }
    p[0] -= 0.05;
    p[2] -= 0.30;   // 30 cm further off in a frame: one-view depth gone wrong
    h.at(p);
    CHECK(!step(g, t += kFrame, {&h}, h));
    bool said = false;
    for (const std::string &l : g.log) said |= l.find("teleport") != std::string::npos;
    CHECK(said);
    // it stays where it jumped to: out until it has settled (0.15 s), then back
    CHECK(!step(g, t += kFrame, {&h}, h));
    CHECK(!step(g, t += kFrame, {&h}, h));
    CHECK(!step(g, t += kFrame, {&h}, h));
    CHECK(!step(g, t += kFrame, {&h}, h));
    CHECK(step(g, t += kFrame, {&h}, h));
}

void JitterLeavesItOut() {
    PubGate g;
    FakeHand h;
    int64_t t = 0;
    for (int i = 0; i < 5; ++i) h.at(kFront), step(g, t += kFrame, {&h}, h);
    CHECK(step(g, t += kFrame, {&h}, h));
    // 15 cm back and forth along the view each frame, as one camera's depth did under a desk
    for (int i = 0; i < 12; ++i) {
        V3 p = kFront;
        p[2] += (i % 2) ? 0.15 : -0.15;
        h.at(p);
        CHECK(!step(g, t += kFrame, {&h}, h));
    }
}

void UnreachableAndMisfitAreLeftOut() {
    PubGate g;
    FakeHand far, near, big;
    far.id = 1, near.id = 2, big.id = 3;
    far.at({0.0, -0.5, -1.2});
    near.at({0.0, 0.0, -0.05});
    big.at(kFront), big.scale = 1.6;
    int64_t t = 0;
    for (int i = 0; i < 10; ++i) {
        const auto out = g.filter(std::vector<const FakeHand *>{&far, &near, &big}, t += kFrame);
        CHECK(out.empty());
    }
}

// A big real hand reads near 1.3 (a 2026-12-07 report: 1.30-1.32, left out every second at a 1.30 limit),
// and a bigger one near 1.4, swinging to 1.51 (a 2026-12-09 report, left out at a 1.50 limit)
void BigRealHandPasses() {
    for (const double scale : {1.32, 1.51, 1.56}) {
        PubGate g;
        FakeHand h;
        h.at(kFront), h.scale = scale;
        int64_t t = 0;
        bool passed = false;
        for (int i = 0; i < 10; ++i) passed = step(g, t += kFrame, {&h}, h);
        CHECK(passed);
    }
}

void FitPointsAreJudgedWhenValid() {
    PubGate g;
    FakeHand h;
    h.at({0.0, -0.5, -1.5});   // the filtered landmarks are out of reach
    h.fit.valid = true;
    for (V3 &p : h.fit.pts) p = kFront;   // but the published fit is in front
    int64_t t = 0;
    bool passed = false;
    for (int i = 0; i < 5; ++i) passed = step(g, t += kFrame, {&h}, h);
    CHECK(passed);
}

void GoneHandStartsOver() {
    PubGate g;
    FakeHand h;
    h.at(kFront);
    int64_t t = 0;
    for (int i = 0; i < 5; ++i) step(g, t += kFrame, {&h}, h);
    CHECK(step(g, t += kFrame, {&h}, h));
    g.filter(std::vector<const FakeHand *>{}, t += kFrame);   // the tracker lost it
    CHECK(!step(g, t += kFrame, {&h}, h));                    // same id: new again
}

void LogsOnceWhenLeftOutAndBack() {
    PubGate g;
    FakeHand h;
    int64_t t = 0;
    for (int i = 0; i < 5; ++i) h.at(kFront), step(g, t += kFrame, {&h}, h);
    g.log.clear();
    h.at({0.0, -0.5, -1.3});
    for (int i = 0; i < 3; ++i) step(g, t += kFrame, {&h}, h);
    CHECK(g.log.size() == 1 && g.log[0].find("left out (unreachable") != std::string::npos);
    g.log.clear();
    h.at(kFront);   // back in reach: a jump, then settled
    for (int i = 0; i < 8; ++i) step(g, t += kFrame, {&h}, h);
    CHECK(g.log.size() == 1 && g.log[0].find("back after") != std::string::npos);
}

// A real swing and a head turn are kept (council, 2026-12-07: jump_m alone dropped them): the palm
// accelerating across the ray from the head. Minimum-jerk moves, as a hand makes them.
double MinJerk(double u) {
    u = std::clamp(u, 0.0, 1.0);
    return u * u * u * (10 - 15 * u + 6 * u * u);
}

// The move starting at every phase of ft-hands' rate (tracker.cpp: the next frame 1/30 s on while the hand
// moves faster than 0.25 m/s, else 2/30 s): from rest the move's first frame comes 2/30 s on.
template <class F>
bool KeptThroughout(F at, double seconds) {
    for (double phase = 0; phase < 2.0 / 30; phase += 0.004) {
        PubGate g;
        FakeHand h;
        double t = 0, dt = 2.0 / 30;
        V3 last = at(-1);
        while (t < 1.0 + phase + seconds + 0.3) {
            const V3 p = at(t - 1.0 - phase);
            h.at(p);
            if (!step(g, int64_t(t * 1e9), {&h}, h) && t > 0.5) return false;
            dt = norm(p - last) / dt > 0.25 ? 1.0 / 30 : 2.0 / 30;
            last = p, t += dt;
        }
    }
    return true;
}

void FastRealMotionIsKept() {
    // a swing 0.60 m sideways in 0.25 s (peak 4.5 m/s, 55 m/s^2)
    CHECK(KeptThroughout([](double s) { V3 p = kFront; p[0] += 0.60 * MinJerk(s / 0.25); return p; }, 0.25));
    // the hand still, the head turning 90 deg in 0.30 s (peak 560 deg/s): the palm sweeps around the head
    CHECK(KeptThroughout([](double s) {
        const double y = 3.14159265 / 2 * MinJerk(s / 0.30);
        return V3{0.5 * std::sin(y), -0.25, -0.5 * std::cos(y)};
    }, 0.30));
}

void NotANumberIsLeftOutAndForgotten() {
    PubGate g;
    FakeHand h;
    int64_t t = 0;
    for (int i = 0; i < 5; ++i) h.at(kFront), step(g, t += kFrame, {&h}, h);
    CHECK(step(g, t += kFrame, {&h}, h));
    h.at({NAN, 0, 0});
    CHECK(!step(g, t += kFrame, {&h}, h));
    h.at(kFront), h.scale = NAN;
    CHECK(!step(g, t += kFrame, {&h}, h));
    h.scale = 1.0, h.smooth[8][2] = NAN;   // a fingertip, not the palm
    CHECK(!step(g, t += kFrame, {&h}, h));
    h.at(kFront);
    h.scale = 1.0;   // a number again, where it was: no jump from the NaN, back once settled
    for (int i = 0; i < 4; ++i) step(g, t += kFrame, {&h}, h);
    CHECK(step(g, t += kFrame, {&h}, h));
    bool teleport = false;
    for (const std::string &l : g.log) teleport |= l.find("teleport") != std::string::npos;
    CHECK(!teleport);
}

}  // namespace

int main() {
    ConfirmedStereoHandPasses();
    MonoGhostNeverPasses();
    SmoothMotionPassesTeleportDoesNot();
    JitterLeavesItOut();
    UnreachableAndMisfitAreLeftOut();
    BigRealHandPasses();
    FitPointsAreJudgedWhenValid();
    GoneHandStartsOver();
    LogsOnceWhenLeftOutAndBack();
    FastRealMotionIsKept();
    NotANumberIsLeftOutAndForgotten();
    if (failures) {
        std::printf("pubgate_test: %d failure(s)\n", failures);
        return 1;
    }
    std::printf("pubgate_test: ok\n");
    return 0;
}
