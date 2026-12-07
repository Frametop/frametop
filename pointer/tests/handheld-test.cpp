// Unit tests for pointer/driver/hands/held.h: when a real controller counts as in a hand, so that
// side's hand controller gives its hand role back.
// Build and run: just test-c (or g++ -std=c++17 -I. pointer/tests/handheld-test.cpp).
#include "pointer/driver/hands/held.h"

#include <cstdio>

static int failures = 0;
#define CHECK(cond, what)                                                  \
    do {                                                                   \
        if (!(cond)) {                                                     \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, what);     \
            ++failures;                                                    \
        }                                                                  \
    } while (0)

using md::Vec3;
using fthand::HeldDetector;

static const Vec3 kFwd{0, 0, 1};
static const Vec3 kTable{0.5, 0.8, -0.5};   // a controller lying on a table
static const Vec3 kNone{};

// Steps `d` every 0.05 s from t to t + span with the same inputs; the last answer.
static bool Run(HeldDetector &d, double &t, double span, bool tracked, Vec3 at, double speed, bool seen, Vec3 palm,
                Vec3 move = {}) {
    bool held = false;
    for (double end = t + span; t < end - 1e-9; t += 0.05) {
        held = d.Update(t, tracked, at, kFwd, speed, seen, palm);
        at = at + move;
    }
    return held;
}

int main() {
    {
        HeldDetector d;
        double t = 0;
        CHECK(!Run(d, t, 2, true, kTable, 0, true, Vec3{0, 1, 0}), "lying still, the hand seen away: not held");
        CHECK(!Run(d, t, 5, true, kTable, 0, false, kNone), "lying still, no hand seen: not held");
        CHECK(Run(d, t, 0.2, true, kTable, 0, true, kTable + Vec3{0.05, 0, 0}), "the palm at it: held");
        CHECK(Run(d, t, 1, true, kTable, 0.5, true, Vec3{0, 1, 0}, Vec3{0.025, 0, 0}),
              "picked up and moving, the hand seen elsewhere: still held");
        CHECK(Run(d, t, 3, true, kTable, 0.5, false, kNone, Vec3{0.025, 0, 0}), "moving, the hand out of view: held");
    }
    {
        HeldDetector d;
        double t = 0;
        CHECK(Run(d, t, 0.3, true, kTable, 0.3, false, kNone, Vec3{0.015, 0, 0}),
              "moving with no hand seen (hand tracking parked, or the hand out of view): in use");
        CHECK(Run(d, t, 0.5, true, kTable, 0, true, Vec3{0, 1, 0}), "just set down, hand away: still held (not resting yet)");
        // resting now (0.75 s still), the hand away for kAwayS: put down
        CHECK(!Run(d, t, 1.0, true, kTable, 0, true, Vec3{0, 1, 0}), "lying still with the hand seen away: put down");
    }
    {
        HeldDetector d;
        double t = 0;
        Run(d, t, 0.3, true, kTable, 0.3, false, kNone, Vec3{0.015, 0, 0});
        CHECK(Run(d, t, 3, true, kTable, 0, false, kNone), "set down, no hand seen: held for a while (it may be in a still hand)");
        CHECK(!Run(d, t, 2, true, kTable, 0, false, kNone), "...put down after kNoHandS of lying still");
    }
    {
        HeldDetector d;
        double t = 0;
        Run(d, t, 0.3, true, kTable, 0, true, kTable);
        CHECK(Run(d, t, 1.0, false, kTable, 0, true, Vec3{0, 1, 0}), "tracking lost: held a while longer");
        CHECK(!Run(d, t, 1.0, false, kTable, 0, true, Vec3{0, 1, 0}), "...and not after kReleaseS");
    }
    {
        // a held controller that only turns (no move) isn't resting
        HeldDetector d;
        double t = 0;
        Run(d, t, 0.2, true, kTable, 0, true, kTable);
        bool held = true;
        for (int i = 0; i < 40; ++i, t += 0.05) {
            const double a = i * 0.05;   // 2.9 deg a step
            held = d.Update(t, true, kTable, Vec3{std::sin(a), 0, std::cos(a)}, 0, true, Vec3{0, 1, 0});
        }
        CHECK(held, "turning in the hand, the hand seen elsewhere: held");
    }
    if (failures) return std::printf("%d failure(s)\n", failures), 1;
    std::printf("handheld-test: ok\n");
    return 0;
}
