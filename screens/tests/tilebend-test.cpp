// A dashboard tile's curve (screens/tilebend.h): its edges on the wall whatever its radius, the wall's own
// radius following the wall, how far round it may bend, its size undone after a resize, and its height.
// Run: g++ -std=c++17 -Wall -Wextra -Werror -o /tmp/t screens/tests/tilebend-test.cpp && /tmp/t
#include "../tilebend.h"

#include <cstdio>
#include <initializer_list>

static int failed = 0;
static void check(const char *what, bool ok) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++failed;
}
static bool near(double a, double b, double tol = 1e-9) { return std::fabs(a - b) <= tol; }

int main() {
    using namespace tilebend;
    const double w = 1.6, d = 3.7, wall = 3.9;
    {
        const Bend b = Of(w, d, wall, {});
        check("flat: as it is", b.radius == 0 && b.width == w && b.back == 0 && Height(w, 0.9, wall, {}) == 0.9 &&
                                    HalfTurn(w, wall, {}) == 0);
    }
    {
        const Bend b = Of(w, d, wall, {wall});
        check("the wall's radius: the span it has flat, round the wall", near(b.width, wall * 2 * std::atan2(w / 2, d)));
        check("...its middle on the wall", near(b.back, wall - d) && near(b.radius, wall));
        check("...as tall as that is wide", near(Height(w, 0.9, wall, {wall}), 0.9 * wall * 2 * std::atan2(w / 2, wall) / w));
    }
    {   // the edges: r sin a to the side, r (1 - cos a) in front of the middle
        bool on = true, tighter = true;
        double last = -1;
        for (const double r : {20.0, 3.9, 2.0, 1.2, 0.9}) {
            const Bend b = Of(w, d, wall, {r});
            const double a = b.width / 2 / b.radius, x = b.radius * std::sin(a), z = d + b.back - b.radius * (1 - std::cos(a));
            on = on && near(b.radius, r) && near(std::hypot(x, z), wall) && near(x / z, w / 2 / d);
            tighter = tighter && b.back > last, last = b.back;
        }
        check("any radius: its edges on the wall, where the flat one's are seen", on);
        check("...its middle further back the tighter it is", tighter);
    }
    {
        const Bend b = Of(w, d, wall, {0.3, 100});
        check("too tight for its width: a radius that bends it 100 degrees", near(b.width / b.radius, 100 * M_PI / 180) && b.radius > 0.3);
        check("...no farther than kMaxDeg, whatever's asked", near(Of(w, d, wall, {0.1, 1000}).width / Of(w, d, wall, {0.1, 1000}).radius, kMaxDeg * M_PI / 180));
    }
    {
        bool undone = true;
        for (const Curve c : {Curve{wall}, Curve{1.2, 100}, Curve{0.3, 100}, Curve{12}})
            for (const double wide : {0.4, 1.6, 4.0, 50.0})   // (50: 163 degrees round, past what one may bend)
                undone = undone && near(HalfTurn(Of(wide, d, wall, c).width, wall, c), std::atan2(wide / 2, d), 1e-6);
        check("a resize: Of undone, capped or not, however wide", undone);
        const double far = HalfTurn(100, wall, {wall});
        check("...past what the wall holds: held there", std::isfinite(far) && far > 0 && near(far, HalfTurn(90, wall, {wall})));
    }
    {
        const double flat = Height(w, 0.9, wall, {1000}), tight = Height(w, 0.9, wall, {0.9});
        check("height: hardly curved, about its flat one", near(flat, 0.9, 0.001));
        check("height: tight, taller (its picture is wider along the curve)", tight > flat);
    }
    {   // on a side of the wall with a radius of its own (tilecurve.h) the tile's as long along it as on the sphere
        bool same = true, tall = true;
        for (const double side : {1.2, 2.0, 8.0}) {
            same = same && near(Height(w, 0.9, wall, {side, kMaxDeg, side}), Height(w, 0.9, wall, {wall}));
            const double turn = std::atan2(w / 2, wall) * wall / side, dist = w / 2 / std::tan(turn);   // (Place's)
            const Curve c{0.9, 100, side};
            const Bend b = Of(w, dist, side, c);
            tall = tall && near(Height(w, 0.9, wall, c), 0.9 * b.width / w * side / std::min(side, dist + b.back));
        }
        check("height at the side: round the wall, as tall as at the centre", same);
        check("...at a radius of its own, as tall as it's bent there", tall);
    }
    std::printf("%s\n", failed ? "FAILED" : "all passed");
    return failed ? 1 : 0;
}
