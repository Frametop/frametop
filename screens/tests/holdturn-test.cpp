// The stick of a controller that holds a panel (holdturn.h).
#include "../holdturn.h"

struct M { float m[3][4]; };

int main() {
    int failed = 0;
    auto check = [&](const char *what, bool ok) {
        std::printf("%s %s\n", ok ? "ok" : "FAIL", what);
        failed += !ok;
    };
    auto near = [](double a, double b) { return std::fabs(a - b) < 1e-4; };
    using namespace holdturn;
    Stick s;
    check("the relay's word", Parse("right 0.500 -0.250", &s) && s.right && near(s.x, 0.5) && near(s.y, -0.25));
    check("...clamped", Parse("left 7 -7", &s) && !s.right && s.x == 1 && s.y == -1);
    check("...and no other", !Parse("head 0 0", &s) && !Parse("left 0", &s) && !Parse("left 0 0 0", &s) && !Parse("left nan 0", &s) && !Parse("", &s));

    auto at = [](double x, double y) { Stick t; t.x = x, t.y = y, t.atMs = 1000; return t; };
    const double tick = 1 / 90.0;
    check("all the way: 90 degrees a second", near(Turn(at(1, 0), 1000, tick) * 90, M_PI / 2) && near(Turn(at(-1, 0), 1000, tick) * 90, -M_PI / 2));
    check("faster the farther it's pushed", Turn(at(0.4, 0), 1000, tick) > 0 && Turn(at(0.4, 0), 1000, tick) < Turn(at(0.7, 0), 1000, tick) / 2);
    check("at rest: nothing", Turn(at(0.15, 0), 1000, tick) == 0);
    check("the stronger direction wins", Turn(at(0.5, 0.6), 1000, tick) == 0 && !Sideways(at(0.5, -0.6), 1000) && Sideways(at(0.6, -0.5), 1000));
    check("the relay went quiet: nothing", Turn(at(1, 0), 1000 + kStaleMs, tick) == 0);
    check("nothing said yet: nothing", !Sideways(Stick{}, 0));
    check("a stall doesn't spin it", near(Turn(at(1, 0), 1000, 3), kLongestTick * M_PI / 2));

    // a panel in front, leaning back a little: its face (+z) goes to the viewer's right (+x)
    const float c = std::cos(0.3f), n = std::sin(0.3f);
    const M p = {{{1, 0, 0, 0.4f}, {0, c, n, 1.2f}, {0, -n, c, -2}}};
    const M t = Turned(p, 0.5);
    check("its centre stays", near(t.m[0][3], 0.4) && near(t.m[1][3], 1.2) && near(t.m[2][3], -2));
    check("its face goes right, and its lean stays", t.m[0][2] > 0.4 && near(t.m[1][2], p.m[1][2]) && near(t.m[1][1], p.m[1][1]));
    check("it's still level", near(t.m[1][0], 0));
    const M back = Turned(t, -0.5);
    check("turned back, it's as it was", near(back.m[0][0], 1) && near(back.m[2][2], p.m[2][2]) && near(back.m[0][2], 0));
    std::printf(failed ? "%d failed\n" : "all passed\n", failed);
    return failed != 0;
}
