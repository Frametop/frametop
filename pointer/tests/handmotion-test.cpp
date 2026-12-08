// Unit tests for the hand controllers' motion (pointer/driver/hands/motion.h): the velocity and frame
// age SteamVR moves a hand's pose on by, at ft-hands' 30 and 60 Hz, with SteamVR's frames at 90 Hz,
// and none when the tracker stalls or the pose jumps.
// Build and run: just test-c (or g++ -std=c++17 -I. pointer/tests/handmotion-test.cpp).
#include "pointer/driver/hands/motion.h"

#include <cmath>
#include <cstdio>

using namespace fthand;

static int failures = 0;
#define CHECK(cond, ...)                                     \
    do {                                                     \
        if (!(cond)) {                                       \
            std::printf("FAIL %s:%d: ", __FILE__, __LINE__); \
            std::printf(__VA_ARGS__);                        \
            std::printf("\n");                               \
            ++failures;                                      \
        }                                                    \
    } while (0)

namespace {

constexpr double kSpeed = 0.5;      // m/s along x
constexpr double kLatency = 0.04;   // capture to the driver reading it (s)
constexpr double kServer = 1 / 90.0;

double Where(double t) { return kSpeed * t; }

// A hand moving steadily, tracked at hz, its pose the filter's slide between the last two frames
// (fh_smooth.h's input, before its low-pass): after a second, SteamVR's pose moved on by the age at
// the velocity is where the hand is, within a millimetre, and the velocity is the hand's.
void Steady(double hz) {
    PoseMotion m;
    const double frame = 1 / hz;
    double nextCapture = 0, prev = 0, capture = 0, arrival = -1;
    bool have = false;
    double worst = 0, worstV = 0;
    for (double now = 0; now < 2; now += kServer) {
        while (nextCapture + kLatency <= now) {
            prev = have ? capture : nextCapture;
            capture = nextCapture, arrival = now, have = true;
            m.Frame(capture, now);
            nextCapture += frame;
        }
        if (!have) continue;
        const double dt = capture - prev, slide = std::fmin(dt, PoseMotion::kMaxSlide);
        const double u = dt > 1e-4 ? std::fmin(1.0, (now - arrival) / slide) : 1.0;
        const double shown = prev + u * dt;
        Pose p;
        p.p = {Where(shown), 1, -0.4};
        m.Sample(p, now);
        if (now < 1) continue;
        const double moved = p.p.x + m.Velocity(now).x * m.Offset(now);
        worst = std::fmax(worst, std::fabs(moved - Where(now)));
        worstV = std::fmax(worstV, std::fabs(m.Velocity(now).x - kSpeed));
        CHECK(m.Offset(now) > kLatency - 1e-6 && m.Offset(now) < kLatency + frame + kServer + 1e-6,
              "%.0f Hz: age %.3f s outside latency..latency+frame", hz, m.Offset(now));
    }
    CHECK(worst < 0.001, "%.0f Hz: moved-on pose %.4f m off the hand", hz, worst);
    CHECK(worstV < 0.05 * kSpeed, "%.0f Hz: velocity off by %.3f m/s", hz, worstV);
}

// No new frame for longer than kMaxAge: the pose holds (no velocity, no move on).
void Stall() {
    PoseMotion m;
    Pose p;
    for (int i = 0; i < 10; ++i) {
        const double t = i / 30.0;
        m.Frame(t, t + kLatency);
        p.p = {Where(t), 1, 0};
        m.Sample(p, t + kLatency);
    }
    const double last = 9 / 30.0 + kLatency;
    CHECK(m.Velocity(last).x > 0.1, "moving: velocity %.3f", m.Velocity(last).x);
    const double later = last + 0.3;
    m.Sample(p, later);
    CHECK(m.Velocity(later).x == 0 && m.Offset(later) == 0, "stalled: velocity %.3f, offset %.3f", m.Velocity(later).x,
          m.Offset(later));
}

// A jump (a game's held aim taking over from the desktop's ray) starts the velocity from rest.
void Jump() {
    PoseMotion m;
    Pose p;
    double now = 0;
    for (int i = 0; i < 30; ++i, now += kServer) {
        if (i % 3 == 0) m.Frame(now - kLatency, now);
        p.p = {Where(now), 1, 0};
        m.Sample(p, now);
    }
    p.p.x += 0.3;
    m.Sample(p, now);
    CHECK(m.Velocity(now).x == 0, "jump: velocity %.3f", m.Velocity(now).x);
}

}  // namespace

int main() {
    Steady(30);
    Steady(60);
    Steady(15);
    Stall();
    Jump();
    if (failures) {
        std::printf("%d failure(s)\n", failures);
        return 1;
    }
    std::printf("handmotion-test: ok\n");
    return 0;
}
