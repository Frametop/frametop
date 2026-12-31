// The mouse's pointer left behind after a change of seat (pointer/helper/strayed.h).
#include "pointer/helper/strayed.h"

#include <cstdio>

using md::Vec3;

static int failed = 0;
static void check(const char *what, bool ok) {
    failed += !ok;
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
}

int main() {
    // The last recenter: the head at 1.2 m, facing -z, and the pointer 2 m ahead.
    const Vec3 seat{0, 1.2, 0}, point{0, 1.2, -2};
    const Vec3 ahead{0, 0, -1}, back{0, 0, 1}, left{-1, 0, 0}, right{1, 0, 0};
    const double rested = 5;

    check("in the same seat it stays", !strayed::Is(seat, ahead, seat, point, rested));
    check("turned right round in the same seat: left there, not lost", !strayed::Is(seat, back, seat, point, rested));
    check("leaning, looking away", !strayed::Is({0.5, 1.2, 0.2}, right, seat, point, rested));
    check("standing up, looking away", !strayed::Is({0.2, 1.75, 0}, left, seat, point, rested));

    check("walked past it: it's behind you", strayed::Is({0, 1.2, -4.5}, ahead, seat, point, rested));
    check("another seat, facing another way", strayed::Is({2, 1.2, 0}, right, seat, point, rested));
    check("another seat, the pointer still in sight", !strayed::Is({1.5, 1.2, 0}, ahead, seat, point, rested));
    check("stepped back, the pointer still ahead", !strayed::Is({0, 1.2, 3}, ahead, seat, point, rested));

    check("not during a stroke", !strayed::Is({0, 1.2, -4.5}, ahead, seat, point, 0.05));
    check("the head at the pointer itself", !strayed::Is(point, ahead, seat, point, rested));

    // Once it's back (a recenter: the anchor is the head), the same place asks for nothing more.
    const Vec3 moved{2, 1.2, 0};
    check("back in front of you: not again", !strayed::Is(moved, right, moved, moved + right * 2, rested));

    if (failed) return std::printf("%d failed\n", failed), 1;
    std::printf("strayed-test: ok\n");
    return 0;
}
