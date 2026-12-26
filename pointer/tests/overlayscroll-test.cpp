// Standalone HelioGlass receives the three-finger drag through SteamVR's stick.
#include "pointer/helper/overlayscroll.h"

#include <cassert>
#include <cstdio>

int main() {
    pinchscroll::Overlay drag;
    const std::string first = "app.helioglass.display.1";
    assert(!drag.Begin("frametop.remote.117"));
    assert(!drag.Begin("valve.steam.gamepadui.bar"));
    assert(drag.Begin(first));

    double now = 10, sx = 0, sy = 0;
    auto tick = [&](const std::string &key) {
        double x, y;
        now += 0.008;
        if (drag.Step(key, now, x, y)) sx = x, sy = y;
        assert(std::abs(sx) <= 1 && std::abs(sy) <= 1);
    };
    auto frame = [&](double y) {
        drag.Move(0, y, 1, now);
        tick(first);
        tick(first);
    };
    frame(0);
    for (int i = 1; i <= 10; ++i) frame(i * 0.01);
    assert(sx == 0 && sy < 0);  // hand up, wheel down
    for (int i = 0; i < 30; ++i) frame(0.1);
    assert(sy == 0);  // held still 10 cm from the start
    drag.End();
    tick(first);
    assert(!drag.Active() && sy == 0);

    assert(drag.Begin(first));
    frame(0);
    for (int i = 1; i <= 8; ++i) frame(-i * 0.01);
    drag.End();
    for (int i = 0; i < 15; ++i) tick(first);
    assert(sy > 0);  // a flick keeps moving
    tick("app.helioglass.display.2");
    assert(!drag.Active() && sx == 0 && sy == 0);

    assert(drag.Begin(first));
    frame(0);
    for (int i = 1; i <= 8; ++i) frame(-i * 0.01);
    drag.End();
    for (int i = 0; i < 400; ++i) tick(first);
    assert(!drag.Active() && sy == 0);
    std::puts("overlayscroll-test: ok");
}
