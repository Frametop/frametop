// Keep in View remembered for an app's panels (viewpin.h): its line in the file, and which window opens there.
#include "../viewpin.h"

#include <cstdio>
#include <cstring>

int main() {
    int failed = 0;
    auto check = [&](const char *what, bool ok) {
        std::printf("%s %s\n", ok ? "ok" : "FAIL", what);
        failed += !ok;
    };
    using namespace viewpin;
    Place p, q;
    p.metres = 1.25, p.level = true;
    const float rel[3][4] = {{0.6f, 0, 0.8f, 0.31f}, {0, 1, 0, -0.12f}, {-0.8f, 0, 0.6f, -1.4f}};
    std::memcpy(p.rel, rel, sizeof rel);
    check("a place reads back as it was", Parse(Text(p), &q) && q.level && std::fabs(q.metres - 1.25) < 1e-6 && [&] {
        for (int i = 0; i < 12; ++i)
            if (std::fabs((&q.rel[0][0])[i] - (&rel[0][0])[i]) > 1e-4) return false;
        return true;
    }());
    p.level = false;
    check("...one that rides on the headset too", Parse(Text(p), &q) && !q.level);
    q.metres = 7;
    check("taken out of view, or never in it: no place, and nothing written over",
          !Parse("off", &q) && !Parse("", &q) && q.metres == 7);
    const std::string good = Text(p);
    check("cut short, or with more after it: no place", !Parse(good.substr(0, good.rfind(' ')), &q) && !Parse(good + " 1", &q));
    check("another kind of line: no place", !Parse("tile " + good.substr(5), &q));
    check("no width: no place", !Parse("head 0 1 0 0 0 0 1 0 0 0 0 1 -1", &q));
    check("not a turn, or not a number: no place", !Parse("head 1 2 0 0 0 0 1 0 0 0 0 1 -1", &q) && !Parse("head 1 nan 0 0 0 0 1 0 0 0 0 1 -1", &q));
    check("farther than anyone put a panel: no place", !Parse("head 1 1 0 0 0 0 1 0 0 0 0 1 -40", &q));
    check("in the room's reach: a place", Parse("head 1 1 0 0 0 0 1 0 0 0 0 1 -4", &q));

    check("an app kept in view opens there", Opens(true, false, false));
    check("one that wasn't doesn't", !Opens(false, false, false));
    check("its second window opens as any new one", !Opens(true, false, true));
    check("one floated off the desktop stays in the room", !Opens(true, true, false));
    std::printf(failed ? "%d failed\n" : "all passed\n", failed);
    return failed != 0;
}
