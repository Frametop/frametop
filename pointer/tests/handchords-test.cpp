// Unit tests for the hand controllers' chords and drag stick (pointer/driver/hands/chords.h):
// made-up fingertip distances at 30 Hz, as ft-hands publishes them.
// Build and run: just test-c (or g++ -std=c++17 -I. pointer/tests/handchords-test.cpp).
#include "pointer/driver/hands/chords.h"
#include "pointer/driver/hands/typinggate.h"

#include <cstdio>

using namespace fthand;

static int failures = 0;
#define CHECK(cond, ...)                                       \
    do {                                                       \
        if (!(cond)) {                                         \
            std::printf("FAIL %s:%d: ", __FILE__, __LINE__);   \
            std::printf(__VA_ARGS__);                          \
            std::printf("\n");                                 \
            ++failures;                                        \
        }                                                      \
    } while (0)

namespace {

constexpr double kDt = 1.0 / 30;
constexpr double kOpen = 0.08, kTouch = 0.01;

// A hand with the given fingers touching the thumb (or a fist).
HandSample Hand(double t, int touching) {
    HandSample s;
    s.t = t, s.tracked = true;
    for (int f = 0; f < 4; ++f) {
        s.tip[f] = touching & (1 << f) ? kTouch : kOpen;
        s.curl[f] = touching & kFist ? 0.9 : 1.9;
    }
    return s;
}

struct Run {
    ChordTracker c;
    double t = 0;
    explicit Run(std::vector<int> mapped) { c.SetMapped(std::move(mapped)); }
    int Step(int touching) {
        t += kDt;
        return c.Update(Hand(t, touching));
    }
};

const std::vector<int> kMapped = {kIndex, kFist, kMiddle, kRing, kLittle, kIndex | kMiddle, kMiddle | kRing};

void SingleFingerThatCantGrowPressesAtOnce() {
    Run r(kMapped);
    r.Step(0);
    CHECK(r.Step(kLittle) == kLittle, "little can't grow into a mapped chord: pressed on its first frame");
    CHECK(r.Step(kLittle) == kLittle, "held");
    CHECK(r.Step(0) == 0, "released");
}

void IndexWaitsForMiddle() {
    Run r(kMapped);
    r.Step(0);
    CHECK(r.Step(kIndex) == 0, "index could become index+middle: it waits");
    CHECK(r.Step(kIndex | kMiddle) == (kIndex | kMiddle), "middle arrived within the wait: the chord");
    CHECK(r.Step(kMiddle) == (kIndex | kMiddle), "one finger letting go keeps the chord held");
    CHECK(r.Step(0) == 0, "all let go: released");
}

void IndexAloneAfterTheWait() {
    Run r(kMapped);
    r.Step(0);
    int held = 0;
    for (int i = 0; i < 4; ++i) held = r.Step(kIndex);
    CHECK(held == kIndex, "index held past the wait is index (got %d)", held);
    CHECK(r.Step(kIndex | kMiddle) == kIndex, "a finger that joins later doesn't change a held chord");
}

void QuickTapPressesForOneUpdate() {
    Run r(kMapped);
    r.Step(0);
    CHECK(r.Step(kIndex) == 0, "waiting");
    CHECK(r.Step(0) == kIndex && r.c.Tapped(), "a tap shorter than the wait is pressed once");
    CHECK(r.Step(0) == 0, "and released at the next update");
}

void FistTakesOver() {
    Run r(kMapped);
    r.Step(0);
    for (int i = 0; i < 3; ++i) r.Step(kIndex);
    CHECK(r.Step(kFist | kIndex) == kFist, "closing the hand: the fist replaces the tap");
    CHECK(r.Step(kFist) == kFist, "held");
    CHECK(r.Step(kIndex) == 0, "opening with the thumb still on the index presses nothing");
    CHECK(r.Step(kIndex) == 0, "not until the fingers open");
    r.Step(0);
    CHECK(r.Step(kLittle) == kLittle, "then taps work again");
}

void HysteresisKeepsAHeldContact() {
    ChordTracker c;
    c.SetMapped(kMapped);
    HandSample s = Hand(0, kLittle);
    CHECK(c.Update(s) == kLittle, "touch");
    s.t += kDt, s.tip[3] = 0.035;   // between begin and end
    CHECK(c.Update(s) == kLittle, "inside the gap: still held");
    s.t += kDt, s.tip[3] = 0.05;
    CHECK(c.Update(s) == 0, "past end: released");
    s.t += kDt, s.tip[3] = 0.03;
    CHECK(c.Update(s) == 0, "back inside the gap from open: not a touch");
}

void LostHandLetsGo() {
    ChordTracker c;
    c.SetMapped(kMapped);
    CHECK(c.Update(Hand(0, kLittle)) == kLittle, "touch");
    HandSample lost;
    lost.t = 0.1;
    CHECK(c.Update(lost) == kLittle, "a short loss holds the chord");
    lost.t = 0.4;
    CHECK(c.Update(lost) == 0, "a longer one lets go");
}

void StickDragsAndTaps() {
    StickTracker s;
    const Vec3 ahead{0, 0, -1};
    s.Update(true, {0, 1, -0.3}, ahead, 0);
    CHECK(s.Touched() && s.X() == 0 && s.Y() == 0, "the stick starts centred where the chord began");
    s.Update(true, {0.005, 1, -0.3}, ahead, 0.05);
    CHECK(s.X() == 0, "inside the dead zone");
    s.Update(true, {0.035, 1, -0.3}, ahead, 0.1);
    CHECK(s.X() > 0.45 && s.X() < 0.55 && std::fabs(s.Y()) < 1e-9, "right is +x, half way (%.2f)", s.X());
    s.Update(true, {0, 1, -0.5}, ahead, 0.2);
    CHECK(s.Y() > 0.99 && std::fabs(s.X()) < 1e-9, "ahead is +y, full (%.2f)", s.Y());
    s.Update(false, {0, 1, -0.5}, ahead, 0.25);
    CHECK(!s.Touched() && s.X() == 0 && s.Y() == 0 && !s.Click(), "released: centred, and a drag is no click");

    s.Update(true, {0, 1, -0.3}, {1, 0, 0}, 1);
    s.Update(true, {0.2, 1, -0.3}, {1, 0, 0}, 1.1);
    CHECK(s.Y() > 0.99, "ahead follows the head's heading when the chord began (%.2f)", s.Y());
    s.Update(false, {}, {}, 1.2);

    s.Update(true, {0, 1, -0.3}, ahead, 2);
    s.Update(false, {0, 1, -0.3}, ahead, 2.15);
    CHECK(s.Click(), "a short still hold clicks the stick");
    s.Update(false, {0, 1, -0.3}, ahead, 2.2);
    CHECK(!s.Click(), "for one update");
}

void ScrollFollowsTheHandsHeight() {
    StickTracker s;
    const Vec3 ahead{0, 0, -1};
    s.Update(true, {0, 1, -0.3}, ahead, 0, true);
    s.Update(true, {0.004, 1.1, -0.5}, ahead, 0.1, true);
    CHECK(s.Scrolling() && s.Y() > 0.99 && s.X() == 0, "up is +y, ahead and a little sideways nothing (%.2f, %.2f)", s.X(), s.Y());
    s.Update(true, {0, 0.9775, -0.3}, ahead, 0.2, true);
    CHECK(s.Y() > -0.51 && s.Y() < -0.49, "down is -y, half way (%.2f)", s.Y());
    s.Update(true, {0, 1.1, -0.3}, ahead, 0.25, true, -1);
    CHECK(s.Y() < -0.99, "inverted (%.2f)", s.Y());
    s.Update(true, {0, 1.1, -0.3}, ahead, 0.28, false);
    CHECK(s.Scrolling(), "one that began as a scroll stays one");
    s.Update(false, {0, 1, -0.3}, ahead, 0.29, true);
    CHECK(!s.Scrolling() && s.Y() == 0 && !s.Click(), "let go: centred, no click");
    s.Update(true, {0, 1, -0.3}, ahead, 1, true);
    s.Update(false, {0, 1, -0.3}, ahead, 1.1, true);
    CHECK(!s.Click(), "a tap doesn't click either");
}

void RightPinchClicksOrScrolls() {
    StickTracker s;
    const Vec3 ahead{0, 0, -1};
    s.Update(true, {0, 1, -0.3}, ahead, 0, true, 1, true);
    s.Update(true, {0, 1.006, -0.3}, ahead, 0.4, true, 1, true);
    s.Update(false, {0, 1.006, -0.3}, ahead, 0.45, true, 1, false);
    CHECK(s.Click() && !s.Scrolling(), "held still and let go: a right click");
    s.Update(false, {0, 1, -0.3}, ahead, 0.5, true);
    CHECK(!s.Click(), "for one update");
    s.Update(true, {0, 1, -0.3}, ahead, 1, true, 1, true);
    s.Update(true, {0, 1.05, -0.3}, ahead, 1.1, true, 1, true);
    CHECK(s.Scrolling() && s.Y() > 0.99, "moved: it scrolls (%.2f)", s.Y());
    s.Update(true, {0, 1, -0.3}, ahead, 1.2, true, 1, true);
    s.Update(false, {0, 1, -0.3}, ahead, 1.3, true);
    CHECK(!s.Click(), "a scroll is no click, though the hand came back");
    s.Update(true, {0, 1, -0.3}, ahead, 2, true, 1, true);
    s.Update(false, {0, 1, -0.3}, ahead, 3, true);
    CHECK(!s.Click(), "nor is a long hold");
}

void LooseChordJoinsEasily() {
    ChordTracker c;
    c.SetMapped(kMapped);
    c.SetLoose(kIndex | kMiddle);
    HandSample s = Hand(0, kIndex);
    s.tip[1] = 0.045;
    CHECK(c.Update(s) == 0, "the middle on its way: waits");
    s.t = 0.09;
    CHECK(c.Update(s) == 0, "past the ordinary wait");
    s.t = 0.10, s.tip[1] = 0.03;
    CHECK(c.Update(s) == (kIndex | kMiddle), "near enough: the chord");
    s.t = 0.2, s.tip[0] = s.tip[1] = kOpen;
    CHECK(c.Update(s) == 0, "let go");
    s = Hand(1, kIndex), s.tip[1] = 0.045;
    c.Update(s);
    s.t = 1.12;
    CHECK(c.Update(s) == kIndex, "it never came: the index alone");
    s.t = 1.2, s.tip[1] = 0.03;
    CHECK(c.Update(s) == kIndex, "and a held one doesn't change");
    c.Reset();
    c.SetLoose(0);
    s = Hand(2, kIndex), s.tip[1] = 0.03;
    c.Update(s);
    s.t = 2.07;
    CHECK(c.Update(s) == kIndex, "not loose (a VR game): the index alone, at the ordinary wait");
}

void QuietStartsNothing() {
    Run r(kMapped);
    r.Step(0);
    r.c.SetQuiet(true);
    CHECK(r.Step(kIndex) == 0, "lowered: the thumb on the index presses nothing");
    CHECK(r.c.HeldBack(), "and says it held one back");
    CHECK(r.Step(kIndex) == 0 && !r.c.HeldBack(), "said once");
    CHECK(r.Step(kFist) == 0, "nor a fist");
    r.Step(0);
    CHECK(r.Step(kMiddle) == 0, "nor another finger");
}

void RaisedStillTouchingWaitsToOpen() {
    Run r(kMapped);
    r.Step(0);
    r.c.SetQuiet(true);
    r.Step(kFist);
    r.c.SetQuiet(false);
    CHECK(r.Step(kFist) == 0, "a curled hand raised presses nothing");
    CHECK(r.Step(kIndex) == 0, "nor its thumb still on the index");
    r.Step(0);
    CHECK(r.Step(kLittle) == kLittle, "opened, then a tap presses");
    r.Step(0);
    CHECK(r.Step(kFist) == kFist, "and a fist grips");
}

void QuietKeepsAHeldChord() {
    Run r(kMapped);
    r.Step(0);
    CHECK(r.Step(kLittle) == kLittle, "pressed while up");
    r.c.SetQuiet(true);
    CHECK(r.Step(kLittle) == kLittle, "lowered while held: still held");
    CHECK(r.Step(0) == 0, "released");
    CHECK(r.Step(kLittle) == 0, "lowered: a new one doesn't start");
}

void LoweredHasAMargin() {
    Lowered l;
    CHECK(!l.Update(0.20), "a hand at the chest");
    CHECK(!l.Update(0.48), "under begin_m: not yet");
    CHECK(l.Update(0.65), "at the waist: lowered");
    CHECK(l.Update(0.47), "within the margin: still lowered");
    CHECK(!l.Update(0.40), "back up past end_m");
}

// A hand typing (typinggate.h) lets go at once: the driver resets its chords and quiets it, so a pinch
// held onto the keyboard presses nothing, there or when the hand comes off still pinched.
void TypingLetsGoAHeldChord() {
    Run r(kMapped);
    r.Step(0);
    CHECK(r.Step(kLittle) == kLittle, "pressed before typing");
    r.c.Reset();
    r.c.SetQuiet(true);
    CHECK(r.Step(kLittle) == 0, "typing: let go");
    r.c.SetQuiet(false);
    CHECK(r.Step(kLittle) == 0, "off the keyboard still touching: nothing");
    r.Step(0);
    CHECK(r.Step(kLittle) == kLittle, "opened, then a tap presses");
}

void TypingGateReadsTheHelper() {
    TypingGate g;
    CHECK(!g.Set("typing 0 0", 0.1) && !g.held[0] && !g.held[1], "none held back");
    CHECK(g.Set("typing 0 1", 0.1) && !g.held[0] && g.held[1], "the right hand");
    CHECK(!g.Set("typing 0 1\n", 2.0) && g.held[1], "the same, a second later");
    CHECK(g.Set("typing 1 1", 0.1) && g.held[0] && g.held[1], "both");
    CHECK(g.Set("typing 1 1", kTypingStale + 0.5) && !g.held[0] && !g.held[1], "stale: the helper stopped");
    CHECK(!g.Set("", -1) && !g.held[0] && !g.held[1], "no file");
    CHECK(!g.Set("garbage", 0.1) && !g.held[0], "unreadable: nothing held back");
    // the pointer quiets hands too (gaze mode, a Frametop ray on a Frametop panel)
    CHECK(g.Set("typing 0 0 quiet 1 1", 0.1) && !g.held[0] && g.quiet[0] && g.quiet[1], "both quiet, none typing");
    CHECK(g.Set("typing 1 0 quiet 0 1", 0.1) && g.held[0] && !g.quiet[0] && g.quiet[1], "the left typing, the right quiet");
    CHECK(g.Set("typing 1 0", 0.1) && g.held[0] && !g.quiet[1], "an older helper's line: nothing quiet");
    g.Set("typing 0 0 quiet 1 1", 0.1);
    CHECK(g.Set("typing 0 0 quiet 1 1", kTypingStale + 0.5) && !g.quiet[0] && !g.quiet[1], "stale: nothing quiet");
}

}  // namespace

int main() {
    SingleFingerThatCantGrowPressesAtOnce();
    IndexWaitsForMiddle();
    IndexAloneAfterTheWait();
    QuickTapPressesForOneUpdate();
    FistTakesOver();
    HysteresisKeepsAHeldContact();
    LostHandLetsGo();
    StickDragsAndTaps();
    RightPinchClicksOrScrolls();
    ScrollFollowsTheHandsHeight();
    LooseChordJoinsEasily();
    QuietStartsNothing();
    RaisedStillTouchingWaitsToOpen();
    QuietKeepsAHeldChord();
    LoweredHasAMargin();
    TypingLetsGoAHeldChord();
    TypingGateReadsTheHelper();
    if (failures) {
        std::printf("%d failure(s)\n", failures);
        return 1;
    }
    std::printf("handchords-test: all passed\n");
    return 0;
}
