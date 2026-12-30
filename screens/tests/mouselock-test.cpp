// Whether a game holds the mouse (screens/mouselock.h; issue 149).
#include "../mouselock.h"

#include <cstdio>

static int failed = 0;
static void check(const char *what, bool ok) {
    failed += !ok;
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
}

int main() {
    using mouselock::Capture;
    {
        Capture c;
        c.Report(false, 0);
        for (int t = 0; t <= 1000; t += 10) {
            c.Motion(t, 0, t);
            if (t % 50 == 0) c.Report(true, t);   // KWin's cursor follows
        }
        check("the cursor follows the laser: not held", !c.Held(1000));
    }
    {
        Capture c;
        c.Report(false, 0);
        int64_t at = -1;
        for (int t = 0; t <= 1000 && at < 0; t += 10) {
            c.Motion(t, 0, t);
            if (c.Held(t)) at = t;
        }
        check("the cursor stays while the laser moves: held, 200 ms on", at >= 200 && at <= 220);
        c.Report(false, 900);
        check("...still, with a report of no move", c.Held(900));
        c.Report(true, 950);
        check("the cursor moves again: let go at once", !c.Held(950));
        c.Motion(2000, 0, 960);
        check("...and one more motion doesn't take it back", !c.Held(960));
    }
    {
        Capture c;
        c.Report(false, 0);
        for (int t = 0; t <= 2000; t += 10) c.Motion(500, 300, t);
        check("the laser at rest, or against the panel's edge: nothing to go by, not held", !c.Held(2000));
        c.Motion(505, 300, 2010), c.Motion(500, 300, 2400);
        check("a few pixels of jitter: not held", !c.Held(2400));
    }
    {
        Capture c;   // (as seen on the Frame: a window that holds nothing was taken for one that does)
        c.Report(true, 0);
        c.Motion(500, 300, 0), c.Motion(500.2, 300, 60);
        c.Motion(540, 300, 700);
        check("a twitch, a rest, then a jump the cursor hasn't answered yet: not held", !c.Held(700));
    }
    {
        Capture c;
        for (int t = 0; t <= 1000; t += 10) c.Motion(t, 0, t);
        check("no report ever (no ft-floatd): not held", !c.Held(1000));
        c.Report(false, 1000);
        c.Motion(2000, 0, 1010);
        check("...held once its reports come", c.Held(1010));
        check("reports stop for 3 s: let go", !c.Held(4000));
        c.Reset();
        check("reset: not held", !c.Held(1010));
    }
    using mouselock::ToEdge;
    check("a hair inside the window's edge: its last pixel", ToEdge(202, 200, 1000, 4) == 200.5 && ToEdge(997, 200, 1000, 4) == 999.5);
    check("...and further in, where it is", ToEdge(205, 200, 1000, 4) == 205 && ToEdge(600, 200, 1000, 4) == 600);
    std::printf(failed ? "%d FAILED\n" : "all passed\n", failed);
    return failed != 0;
}
