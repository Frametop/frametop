// The 3D mouse kept on one panel (pointer/helper/confine.h; issue 149).
#include "pointer/helper/confine.h"

#include <algorithm>
#include <cstdio>

static int failed = 0;
static void check(const char *what, bool ok) {
    failed += !ok;
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
}
static bool near(double a, double b, double by) { return std::fabs(a - b) <= by; }

int main() {
    // A panel 40 by 20 degrees, about yaw `middle`.
    double middle = 0;
    int casts = 0;
    auto on = [&](double yaw, double pitch) {
        ++casts;
        const double d = std::remainder(yaw - middle, 360.0);
        return std::fabs(d) <= 20 && std::fabs(pitch) <= 10;
    };
    confine::Keeper k;
    double yaw = 90, pitch = 0;
    check("off the panel with nothing known: the caller's", !k.Keep(on, yaw, pitch) && yaw == 90 && pitch == 0);
    yaw = 5, pitch = 3, casts = 0;
    check("on the panel: left alone, one test", k.Keep(on, yaw, pitch) && yaw == 5 && pitch == 3 && casts == 1);
    yaw = 60, pitch = 3;
    check("past its side: at the side", k.Keep(on, yaw, pitch) && near(yaw, 20, 0.06) && near(pitch, 3, 0.06) && on(yaw, pitch));
    yaw += 5, pitch -= 6;
    check("pushing on, down: slides down the side", k.Keep(on, yaw, pitch) && near(yaw, 20, 0.06) && near(pitch, -3, 0.06));
    yaw += 5, pitch -= 80;
    check("a flick at the corner: in the corner", k.Keep(on, yaw, pitch) && near(yaw, 20, 0.06) && near(pitch, -10, 0.1));
    yaw -= 4, pitch += 2;
    check("and back: at once, no slack to take up", k.Keep(on, yaw, pitch) && near(yaw, 16, 0.06) && near(pitch, -8, 0.1));
    casts = 0, yaw = 90, pitch = 90;
    k.Keep(on, yaw, pitch);
    check("a push costs at most three searches", casts <= 2 + 3 * (confine::kSteps + 1));

    middle = 179, k.Forget(), yaw = 178, pitch = 0;
    k.Keep(on, yaw, pitch);
    yaw = -178;
    check("across the back (180 to -180): moves on", k.Keep(on, yaw, pitch) && yaw == -178);
    yaw = -120;
    check("...and stops at the side there", k.Keep(on, yaw, pitch) && near(std::remainder(yaw - 199, 360.0), 0, 0.1));

    middle = 0;
    yaw = -170, pitch = 0;
    check("the panel moved away: the caller aims at it", !k.Keep(on, yaw, pitch) && yaw == -170);
    std::printf(failed ? "%d FAILED\n" : "all passed\n", failed);
    return failed != 0;
}
