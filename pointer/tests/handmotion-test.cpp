// Unit tests for the hand controllers' motion (pointer/driver/hands/motion.h): the velocity and frame
// age SteamVR moves a hand's pose on by, at ft-hands' 30 and 60 Hz with SteamVR's frames at 90 Hz,
// through the real aim filter (rayaim.h, Held and HeldAt, read every SteamVR frame as
// handcontrollers.cpp does); none when the tracker stalls, the pose jumps or the motion is reset.
// Build and run: just test-c (or g++ -std=c++17 -I. pointer/tests/handmotion-test.cpp).
#include "pointer/driver/hands/motion.h"
#include "pointer/driver/hands/heldpose.h"
#include "pointer/driver/hands/rayaim.h"

#include <cmath>
#include <cstdio>
#include <random>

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

constexpr double kLatency = 0.035;   // capture to the driver reading it (s)
constexpr double kServer = 1 / 90.0;
constexpr double kLead = 0.02;       // how far ahead of now SteamVR shows a frame (s)

struct Run {
    double worstBack = 0;   // the biggest step backwards of the shown pose (m)
    double stepRms = 0;     // its steps' RMS off the hand's (m)
    double biggest = 0;     // its biggest step (m)
    double velocity = 0;    // the velocity sent at the end of the moving part (m/s)
    double offset = 0;      // the age sent then (s)
    double stalledV = 1, stalledOffset = 1;   // what's sent long after a stall
};

// A hand moving along x at speed, held (a game's aim), tracked at hz with up to jitter of arrival
// jitter; with stall, it stops dead at 1 s and the tracker sees nothing from then to 1.22 s. Each
// SteamVR frame, the pose SteamVR shows: the filter's output moved on by velocity x (age + lead).
Run Drive(double hz, double speed, double jitter, bool stall) {
    RayAim aim;
    PoseMotion m;
    const PoseTrim trim{};
    std::mt19937 rng(7);
    std::uniform_real_distribution<double> J(0, jitter);
    const double frame = 1 / hz;
    double next = 0, nextArr = kLatency + J(rng), prev = 0, dev2 = 0;
    int n = 0;
    bool have = false, ps = false;
    Run r;
    for (double now = 0; now < 2; now += kServer) {
        while (nextArr <= now) {
            const bool hidden = stall && next > 1.0 && next < 1.22;
            const double x = speed * std::fmin(next, stall ? 1.0 : 1e9);
            if (!hidden) {
                aim.Held(1, {{x, 1.2, -0.4}, {1, 0, 0, 0}}, next, now, false);
                m.Frame(next, now);
                have = true;
            }
            next += frame, nextArr = next + kLatency + J(rng);
        }
        if (!have) continue;
        const Pose raw = HeldAim(aim.HeldAt(1, now), trim, true) * Inverse(TipOffset(true));
        m.Sample(raw, now);
        const double shown = raw.p.x + m.Velocity(now).x * (m.Offset(now) + kLead);
        if (stall && now > 0.98 && now < 1.0) r.velocity = m.Velocity(now).x, r.offset = m.Offset(now);
        if (!stall && now > 1.88 && now < 1.9) r.velocity = m.Velocity(now).x, r.offset = m.Offset(now);
        if (stall && now > 1.18 && now < 1.2) r.stalledV = m.Velocity(now).x, r.stalledOffset = m.Offset(now);
        if (now > 0.8 && now < (stall ? 1.6 : 1.9)) {
            if (ps) {
                const double d = shown - prev, ideal = stall && now > 1.0 + kLatency ? 0 : speed * kServer;
                r.worstBack = std::fmax(r.worstBack, -d);
                r.biggest = std::fmax(r.biggest, std::fabs(d));
                dev2 += (d - ideal) * (d - ideal), ++n;
            }
            prev = shown, ps = true;
        }
    }
    r.stepRms = std::sqrt(dev2 / n);
    return r;
}

// Moving steadily: the shown pose steps evenly forward (no step back, the sawtooth 60 Hz tracking on
// 90 Hz frames gave when the velocity was measured over the time the pose shows), the velocity is
// the hand's, and the age is the latency (read on a SteamVR frame) plus about a frame.
void Steady(double hz, double speed, double jitter) {
    const Run r = Drive(hz, speed, jitter, false);
    CHECK(r.worstBack < 0.0005, "%.0f Hz %.1f m/s jitter %.0f ms: a step back of %.1f mm", hz, speed, jitter * 1e3,
          r.worstBack * 1e3);
    CHECK(r.stepRms < 0.003, "%.0f Hz %.1f m/s jitter %.0f ms: steps %.2f mm RMS off the hand's", hz, speed, jitter * 1e3,
          r.stepRms * 1e3);
    CHECK(std::fabs(r.velocity - speed) < 0.1 * speed, "%.0f Hz %.1f m/s: velocity %.3f m/s", hz, speed, r.velocity);
    CHECK(r.offset > kLatency && r.offset < kLatency + 1 / hz + jitter + kServer + 0.002, "%.0f Hz: age %.3f s", hz, r.offset);
}

// The tracker loses a moving hand (it stopped dead): the velocity fades once a frame is overdue
// instead of carrying the hand on and snapping it back, and nothing is sent past kStale.
void Stall(double hz) {
    const Run r = Drive(hz, 1.0, 0.003, true);
    CHECK(r.velocity > 0.8, "%.0f Hz: moving before the stall: velocity %.3f", hz, r.velocity);
    CHECK(r.biggest < 0.025, "%.0f Hz stall: a step of %.1f mm", hz, r.biggest * 1e3);
    CHECK(r.stalledV == 0 && r.stalledOffset == 0, "%.0f Hz stalled: velocity %.3f, age %.3f", hz, r.stalledV,
          r.stalledOffset);
}

// A jump faster than kMaxSpeed between two SteamVR frames starts the velocity from rest, and Reset()
// (the desktop's ray to a game's held aim, a new trim) sends nothing until the next frame.
void Jump() {
    PoseMotion m;
    Pose p;
    double now = 0;
    for (int i = 0; i < 30; ++i, now += kServer) {
        if (i % 3 == 0) m.Frame(now - kLatency, now);
        p.p = {0.5 * now, 1, 0};
        m.Sample(p, now);
    }
    CHECK(m.Velocity(now - kServer).x > 0.3, "moving: velocity %.3f", m.Velocity(now - kServer).x);
    p.p.x += 0.3;
    m.Sample(p, now);
    CHECK(m.Velocity(now).x == 0, "jump: velocity %.3f", m.Velocity(now).x);

    m.Reset();
    CHECK(m.Velocity(now).x == 0 && m.Offset(now) == 0, "reset: velocity %.3f, age %.3f", m.Velocity(now).x,
          m.Offset(now));
    m.Frame(now - kLatency, now);
    p.p.x += 0.03;   // a small jump (3 cm, under kMaxSpeed) right after a reset: not motion
    m.Sample(p, now);
    CHECK(m.Velocity(now).x == 0, "after a reset: velocity %.3f", m.Velocity(now).x);
}

// A stale first frame (shared memory opened again after a while) doesn't hold the age at kMaxAge:
// after a third of a second of fresh 30 Hz frames it's the latency plus a frame.
void StaleFirst() {
    PoseMotion m;
    m.Frame(-10, 0);
    double now = 0;
    for (int i = 1; i <= 10; ++i) now = i / 30.0 + kLatency, m.Frame(i / 30.0, now);
    CHECK(m.Offset(now) < PoseMotion::kMaxAge - 0.01, "stale first frame: age %.3f s", m.Offset(now));
}

}  // namespace

int main() {
    for (double hz : {30.0, 60.0})
        for (double speed : {0.6, 1.5})
            for (double jitter : {0.0, 0.006}) Steady(hz, speed, jitter);
    Stall(30);
    Stall(60);
    Jump();
    StaleFirst();
    if (failures) {
        std::printf("%d failure(s)\n", failures);
        return 1;
    }
    std::printf("handmotion-test: ok\n");
    return 0;
}
