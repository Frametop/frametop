// The laser's height limit (pointer/helper/laserfloor.h): the level eyes' height, the limit and its way
// back, a gesture let finish, and the switch.
// Run: g++ -std=c++17 -Wall -Wextra -Werror -o /tmp/t pointer/tests/laserfloor-test.cpp && /tmp/t
#include "../helper/laserfloor.h"

#include <cmath>
#include <cstdio>
#include <initializer_list>

static int failed = 0;
#define CHECK(c, what)                                     \
    do {                                                   \
        const bool ok_ = (c);                              \
        std::printf("%s %s\n", ok_ ? "ok  " : "FAIL", what); \
        if (!ok_) ++failed;                                \
    } while (0)

int main() {
    using namespace laserfloor;
    const auto near = [](double a, double b) { return std::fabs(a - b) < 1e-9; };
    CHECK(near(LevelEyeY(1.6, 0, 1), 1.6), "level: the headset's own height");
    {   // a nod about the neck moves the headset, not the level eyes
        const double neckY = 1.5;
        bool same = true;
        for (const double deg : {-30.0, 20.0, 45.0, 70.0}) {   // (down positive)
            const double a = deg * M_PI / 180, fwdY = -std::sin(a), upY = std::cos(a);
            const double headY = neckY + 0.10 * upY + 0.08 * fwdY;
            same = same && near(LevelEyeY(headY, fwdY, upY), neckY + 0.10);
        }
        CHECK(same, "nodding down or up: the same height as level");
    }
    Floor f;
    Params p;
    {   // (council, 2026-12-20: it kept its laser until it let go)
        Floor first;
        Params on;
        on.on = true, on.below = 0.30, first.SetParams(on);
        CHECK(first.Hand(0, 0.42, true) && first.Low(0), "first seen low and pinching (typing): no laser");
        Floor chord;
        chord.SetParams(on);
        chord.Hand(0, 0.29, false), chord.Button(0, true);
        CHECK(!chord.Hand(0, 0.31, true) && !chord.Low(0), "a hand controller's button down since the frame over it: goes on under it");
        chord.Button(0, false), chord.Hand(0, 0.31, false), chord.Button(0, true);
        CHECK(!chord.Hand(0, 0.31, true) && chord.Low(0), "...one that comes once it's low: still none");
        Floor tap;
        tap.SetParams(on);
        tap.Hand(0, 0.29, false), tap.Button(0, true), tap.Button(0, false);
        CHECK(tap.Hand(0, 0.31, true) && tap.Low(0), "a button let go before the next frame: a pinch there is a new one");
        Floor unseen;
        unseen.SetParams(on);
        unseen.Button(0, true);
        CHECK(unseen.Hand(0, 0.42, true) && unseen.Low(0), "a button before the hand was ever seen, low: no laser");
        Floor lost;
        lost.SetParams(on);
        lost.Hand(0, 0.20, false), lost.Hand(0, 0.20, true);
        for (int i = 0; i < 3; ++i) lost.Unseen(0);
        CHECK(!lost.Hand(0, 0.35, true) && !lost.Low(0), "lost for a few frames in the middle of a drag: it goes on");
        for (int i = 0; i < 30; ++i) lost.Unseen(0);
        CHECK(lost.Hand(0, 0.35, true) && lost.Low(0), "lost for longer, back low and pinching: no laser");
    }
    f.Hand(1, 0.50, false);
    CHECK(!f.Low(1), "off: a low hand keeps its laser");
    p.on = true, p.below = 0.30;
    f.SetParams(p);
    CHECK(f.Hand(1, 0.50, false) && f.Low(1), "switched on: a hand already low loses it at the next frame, without moving");
    CHECK(!f.Low(0), "...not the other one");
    CHECK(!f.Hand(0, 0.29, false) && !f.Low(0), "just over the limit: a laser");
    CHECK(f.Hand(0, 0.30, false) && f.Low(0), "at the limit: none, at once");
    CHECK(!f.Hand(0, 0.27, false) && f.Low(0), "back over it by less than 4 cm: still none");
    CHECK(f.Hand(0, 0.25, false) && !f.Low(0), "4 cm and more over it: back");
    CHECK(!f.Hand(0, 0.25, true), "a drag begun over it");
    CHECK(!f.Hand(0, 0.45, true) && !f.Hand(0, 0.50, true) && !f.Low(0), "...goes on under it");
    CHECK(f.Hand(0, 0.45, false) && f.Low(0), "...let go: no laser");
    CHECK(!f.Hand(0, 0.45, true) && f.Low(0), "a pinch begun low (a thumb on the keys): still none");
    f.Hand(0, 0.20, false);
    CHECK(f.Hand(0, 0.33, true) && f.Low(0), "a pinch that begins as the hand comes under it (typing): none");
    p.below = 0.60;
    f.SetParams(p);
    CHECK(f.Hand(0, 0.45, false) && !f.Low(0), "the limit moved lower: the laser's back");
    CHECK(!f.Low(-1) && !f.Low(2), "no such side: not low");
    p.below = 0.30;
    f.SetParams(p);
    CHECK(f.Hand(0, 0.40, false) && f.Low(0) && f.Low(1), "both low");
    p.on = false;   // (the left hand not seen while it's off)
    f.SetParams(p);
    CHECK(!f.Hand(1, 0.40, true) && !f.Low(1), "off: a drag down low");
    p.on = true;
    f.SetParams(p);
    CHECK(!f.Hand(0, 0.28, false) && !f.Low(0), "low while it was off, over the limit now: a laser");
    CHECK(!f.Hand(1, 0.40, true) && !f.Low(1), "switched on in the middle of a drag: it goes on");
    p.on = false;
    f.SetParams(p);
    CHECK(!f.Low(1) && !f.Hand(1, 0.9, false), "off again: nothing is low, nothing to log");
    std::printf("%s\n", failed ? "FAILED" : "all passed");
    return failed ? 1 : 0;
}
