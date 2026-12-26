// Turning a panel a controller holds, with its grip (holdturn.h).
#include "../holdturn.h"

struct M { float m[3][4]; };

int main() {
    int failed = 0;
    auto check = [&](const char *what, bool ok) {
        std::printf("%s %s\n", ok ? "ok" : "FAIL", what);
        failed += !ok;
    };
    auto near = [](double a, double b) { return std::fabs(a - b) < 1e-3; };
    using namespace holdturn;
    bool right, down;
    check("the relay's word", Parse("right 1", &right, &down) && right && down && Parse("left 0", &right, &down) && !right && !down);
    check("...and no other", !Parse("head 1", &right, &down) && !Parse("left", &right, &down) && !Parse("left 2", &right, &down) && !Parse("left 1 1", &right, &down));

    Grip g;
    g.Said(true, 1000);
    check("squeezed already as the hold began: doesn't turn", !g.Turns(1000));
    g.Said(false, 1100), g.Said(true, 1200);
    check("let go and squeezed: turns", g.Turns(1200));
    check("the relay went quiet: let go", !g.Turns(1200 + kStaleMs));

    const M ahead = posemath::Identity<M>();
    check("aim: straight ahead", near(AimOf(ahead).yaw, 0) && near(AimOf(ahead).pitch, 0));

    // a panel 2 m ahead at 1.2 m, held by its bar under it
    const M p = {{{1, 0, 0, 0.4f}, {0, 1, 0, 1.2f}, {0, 0, 1, -2}}};
    const double bar[3] = {0.5, 0.8, -2};
    auto turned = [&](Aim from, Aim to) {
        Turn<M> t;
        t.Begin(p, bar, from);
        for (int i = 0; i < 200; ++i) t.Step(to, 1 / 90.0);
        return t.Step(to, 1 / 90.0);
    };
    auto barAt = [&](const M &q, double out[3]) {   // where the held point of the panel is now
        const double in[3] = {bar[0] - 0.4, bar[1] - 1.2, 0};
        for (int r = 0; r < 3; ++r) out[r] = q.m[r][0] * in[0] + q.m[r][1] * in[1] + q.m[r][2] * in[2] + q.m[r][3];
    };
    const double deg = M_PI / 180;
    const M l = turned({0, 0}, {10 * deg, 0});
    check("aimed 10 degrees left: 20 degrees about up, as the aim goes", near(l.m[0][2], std::sin(20 * deg)) && near(l.m[1][1], 1));
    const M u = turned({0, 0}, {0, 10 * deg});
    check("aimed up: about the side-to-side line, as the aim goes, and still level", near(u.m[1][2], -std::sin(20 * deg)) && near(u.m[1][0], 0));
    double at[3];
    barAt(l, at);
    check("the point it's held by stays", near(at[0], bar[0]) && near(at[1], bar[1]) && near(at[2], bar[2]));
    const M side = turned({90 * deg, 0}, {90 * deg, 10 * deg});
    check("facing left, up leans it about your own side to side", near(side.m[0][1], std::sin(20 * deg)) || near(side.m[0][1], -std::sin(20 * deg)));
    const M most = turned({0, 0}, {0, 70 * deg});
    check("no farther up than 80 degrees", near(most.m[1][1], std::cos(80 * deg)));
    const M round = turned({179 * deg, 0}, {-179 * deg, 0});
    check("across the back it goes the short way", near(round.m[0][2], std::sin(4 * deg)));

    Turn<M> t;
    t.Begin(p, bar, {0, 0});
    const M first = t.Step({10 * deg, 0}, 1 / 90.0);
    check("a jump is evened out", first.m[0][2] > 0 && first.m[0][2] < std::sin(20 * deg) / 3);
    const M same = t.Step({10 * deg, 0}, 0);
    check("no time, no move", near(same.m[0][2], first.m[0][2]));
    std::printf(failed ? "%d failed\n" : "all passed\n", failed);
    return failed != 0;
}
