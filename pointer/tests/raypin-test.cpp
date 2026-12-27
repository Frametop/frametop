// The spot a held pinch keeps the hand's laser on (pointer/helper/raypin.h).
#include "pointer/helper/raypin.h"

#include <cstdio>

using namespace md;

static int failed = 0;
static void check(const char *what, bool ok) {
    failed += !ok;
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
}

// Where a ray from `from` meets a panel in the plane z = -2.
static Vec3 onPanel(Vec3 from, double yaw, double pitch) {
    const Vec3 d = Direction(yaw, pitch);
    return from + d * ((-2 - from.z) / d.z);
}

int main() {
    raypin::Pin pin;
    double yaw = 12, pitch = -7;
    check("no spot yet: the aim is left alone", !pin.Aim({0, 1, 0}, 89, yaw, pitch) && yaw == 12 && pitch == -7);

    const Vec3 hand{0.2, 1.1, -0.3};
    const Vec3 spot = onPanel(hand, yaw, pitch);
    pin.Set(spot);
    check("from where it began, the aim is the locked one",
          pin.Aim(hand, 89, yaw, pitch) && std::fabs(yaw - 12) < 1e-9 && std::fabs(pitch + 7) < 1e-9);

    // A scroll: 20 cm up, a little across and toward the panel.
    double most = 0, slid = 0;
    for (int i = 0; i <= 20; ++i) {
        const Vec3 at = hand + Vec3{0.03, 0.20, -0.05} * (i / 20.0);
        slid = std::max(slid, Length(onPanel(at, 12, -7) - spot));
        pin.Aim(at, 89, yaw, pitch);
        most = std::max(most, Length(onPanel(at, yaw, pitch) - spot));
    }
    check("the dot stays on the spot as the hand scrolls", most < 1e-9);
    check("(with only the direction held it slid as far as the hand)", slid > 0.15);

    yaw = 3, pitch = 4;
    check("a hand at the spot keeps the aim it had", !pin.Aim(spot + Vec3{0, 0, 0.02}, 89, yaw, pitch) && yaw == 3 && pitch == 4);
    check("the pitch stays in its limits", pin.Aim(spot - Vec3{0, 1, 0}, 85, yaw, pitch) && pitch == 85);
    return failed != 0;
}
