// The hands' touch-screen scroll (screens/handscroll.h), at 90 frames and 30 hand frames a second.
#include "../handscroll.h"

#include <cstdio>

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

struct Run {
    handscroll::Scroll s;
    double t = 100, x = 0, y = 0, rate = 1, sumX = 0, sumY = 0;
    int id = 1;
    void Frames(int n) {
        for (int i = 0; i < n; ++i) {
            t += 1.0 / 90;
            double dx, dy;
            if (s.Take(t, &dx, &dy)) sumX += dx, sumY += dy;
        }
    }
    // The hand moves by (dx, dy) over `secs`, held.
    void Move(double dx, double dy, double secs) {
        const int n = int(secs * 30 + 0.5);
        for (int i = 0; i < n; ++i) x += dx / n, y += dy / n, s.Word(id, x, y, rate, t), Frames(3);
    }
    void Rest(int n) { for (int i = 0; i < n; ++i) s.Word(id, x, y, rate, t), Frames(3); }
};

void FollowsTheHand() {
    Run r;
    r.Move(0.001, 0.003, 0.1);
    CHECK(r.sumY == 0 && r.sumX == 0, "a little wobble scrolls nothing (%.2f)", r.sumY);
    r.Move(0.004, 0.102, 1.0);
    r.Rest(10);
    CHECK(r.sumY > 11 && r.sumY < 14, "10 cm up, slowly: about 12 notches down (%.2f)", r.sumY);
    CHECK(r.sumX == 0, "and nothing sideways (%.2f)", r.sumX);
    const double was = r.sumY;
    r.s.End(r.id);
    r.Frames(90);
    CHECK(r.sumY == was && !r.s.Flinging(), "let go at rest: it stays (%.2f)", r.sumY - was);
}

void FasterGoesFurther() {
    Run slow, fast;
    slow.Move(0, -0.2, 2.0), slow.Rest(10);
    fast.Move(0, -0.2, 0.2), fast.Rest(10);
    CHECK(slow.sumY < -20 && fast.sumY < 1.5 * slow.sumY, "the same 20 cm down, fast: further (%.1f, %.1f)", slow.sumY, fast.sumY);
}

void FlickGoesOnAndStops() {
    Run r;
    r.Move(0, 0.2, 0.2);
    const double held = r.sumY;
    r.s.End(r.id);
    CHECK(r.s.Flinging(), "let go moving: a fling");
    r.Frames(9);
    CHECK(r.sumY > held + 5, "it goes on (%.1f)", r.sumY - held);
    r.Frames(300);
    CHECK(!r.s.Flinging() && r.sumY < held + 100, "and stops (%.1f)", r.sumY - held);
}

void ANewPinchStopsIt() {
    Run r;
    r.Move(0, 0.2, 0.2);
    r.s.End(r.id);
    r.Frames(5);
    r.id = 2, r.x = r.y = 0;
    const double was = r.sumY;
    r.Rest(10);
    CHECK(r.sumY == was && r.s.Held(), "caught (%.2f)", r.sumY - was);
}

void SpeedAndInvert() {
    Run half, back;
    half.rate = 0.5, back.rate = -1;
    half.Move(0, 0.1, 1), half.Rest(10);
    back.Move(0, 0.1, 1), back.Rest(10);
    CHECK(half.sumY > 5 && half.sumY < 7, "half speed (%.2f)", half.sumY);
    CHECK(back.sumY < -11, "inverted (%.2f)", back.sumY);
}

void SidewaysGoesWithTheHand() {
    Run r;
    r.Move(0.1, 0.02, 1), r.Rest(10);
    CHECK(r.sumX < -10 && r.sumY == 0, "right: the content goes right (%.2f, %.2f)", r.sumX, r.sumY);
}

void LostEndsQuietly() {
    Run r;
    r.Move(0, 0.2, 0.2);
    r.Frames(60);
    CHECK(!r.s.Held() && !r.s.Flinging(), "not heard of: over, no fling");
    r.s.End(r.id);
    CHECK(!r.s.Flinging(), "a late end changes nothing");
}

}  // namespace

int main() {
    FollowsTheHand();
    FasterGoesFurther();
    FlickGoesOnAndStops();
    ANewPinchStopsIt();
    SpeedAndInvert();
    SidewaysGoesWithTheHand();
    LostEndsQuietly();
    std::printf(failures ? "%d failure(s)\n" : "handscroll-test: all passed\n", failures);
    return failures ? 1 : 0;
}
