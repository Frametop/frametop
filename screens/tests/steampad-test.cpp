// steampad.h: which Steam game has the gamepads.
//
//   g++ -std=c++17 -Iscreens screens/tests/steampad-test.cpp
#include "steampad.h"

#include <cstdio>

using namespace steampad;

static int failures = 0;
#define CHECK(cond)                                                                \
    do {                                                                           \
        if (!(cond)) std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond), ++failures; \
    } while (0)

int main() {
    const std::vector<Panel> none, one = {{199, 10, false}}, two = {{199, 10, false}, {200, 20, false}},
                             tiled = {{199, 10, true}};
    Owner o;
    CHECK(o.Tick(none, 0, false, false, false) == 0);
    CHECK(o.Tick(one, 0, false, false, false) == 10);       // a game opens: it has the pads
    CHECK(o.Tick(two, 0, false, false, false) == 20);       // another one opens
    o.Clicked(199);
    CHECK(o.Tick(two, 0, false, false, false) == 10);       // the first is clicked
    CHECK(o.Tick(two, 0, false, true, false) == 0);         // the Steam menu opens: its
    o.Clicked(200);
    CHECK(o.Tick(two, 0, false, true, false) == 20);        // a click on a game while it's open
    CHECK(o.Tick(two, 0, false, true, false) == 20);
    CHECK(o.Tick(one, 0, false, false, false) == 10);       // that game quits: the other's
    CHECK(o.Tick(one, 0, false, true, false) == 0);
    CHECK(o.Tick(two, 0, false, true, false) == 20);        // a game started from the menu
    CHECK(o.Tick(two, 0, false, false, true) == 0);         // a VR game runs
    CHECK(o.Tick(none, 30, true, false, false) == 30);      // the theater's game
    CHECK(o.Tick(none, 0, true, false, false) == kStream);  // what Remote Play streams
    CHECK(o.Tick(none, 0, true, true, false) == 0);
    Owner t;                                                // a game tiled on the dashboard
    CHECK(t.Tick(tiled, 0, false, false, false) == 10);
    CHECK(t.Tick(tiled, 0, false, true, false) == 10);      // which opens: it's in view, and keeps them
    t.SteamClicked();
    CHECK(t.Tick(tiled, 0, false, true, false) == 0);       // Steam's window beside it is clicked
    CHECK(t.Tick(tiled, 0, false, true, false) == 0);
    t.Clicked(199);
    CHECK(t.Tick(tiled, 0, false, true, false) == 10);
    t.SteamClicked();
    CHECK(t.Tick(tiled, 0, false, true, false) == 0);
    CHECK(t.Tick(tiled, 0, false, false, false) == 10);     // closed: the game's again
    std::printf(failures ? "FAILED\n" : "steampad-test: ok\n");
    return failures ? 1 : 0;
}
