// Unit tests for SteamVR's setup (pointer/helper/vrsetup.h): when the helper says SteamVR is
// starting a game or setting up the room, and when its own hand ray steps aside.
// Build and run: just test-c (or g++ -std=c++17 -I. pointer/tests/vrsetup-test.cpp).
#include "pointer/helper/vrsetup.h"

#include <cstdio>

static int failures = 0;
#define CHECK(cond, what)                                                  \
    do {                                                                   \
        if (!(cond)) {                                                     \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, what);     \
            ++failures;                                                    \
        }                                                                  \
    } while (0)

int main() {
    vrsetup::Watch w;
    CHECK(!w.Now(false, false, 0), "nothing starting: no setup");
    CHECK(w.Now(true, false, 1), "a game starting (its room setup runs now): setup");
    CHECK(!w.Now(true, true, 2), "the game runs: setup over, whatever the state says");

    w.Started(10);
    CHECK(w.Now(false, false, 11), "room setup started from the menu: setup");
    CHECK(w.Now(false, false, 10 + vrsetup::kRoomSetupMax - 1), "...for as long as it runs");
    w.Finished();
    CHECK(!w.Now(false, false, 12), "...finished: over");
    w.Started(20);
    CHECK(!w.Now(false, false, 20 + vrsetup::kRoomSetupMax + 1), "never said it finished: over after kRoomSetupMax");
    w.Started(30);
    CHECK(!w.Now(false, true, 31), "a game ran: over");
    CHECK(!w.Now(false, false, 32), "...and stays over");

    using vrsetup::HandsAllowed;
    CHECK(HandsAllowed(false, false, false, false, false), "the desktop: hands");
    CHECK(!HandsAllowed(true, false, false, false, false), "the headset off: none");
    CHECK(!HandsAllowed(false, true, false, true, false), "paused for a game: none");
    CHECK(HandsAllowed(false, true, true, true, false), "...unless the dashboard is open");
    CHECK(HandsAllowed(false, true, false, false, false), "a game Frametop isn't paused for: hands");
    CHECK(!HandsAllowed(false, false, false, false, true), "the hands are SteamVR's controllers (room setup): none");
    CHECK(HandsAllowed(false, true, true, true, true), "...the dashboard open in a game: hands, as before");
    if (failures) return std::printf("%d failure(s)\n", failures), 1;
    std::printf("vrsetup-test: ok\n");
    return 0;
}
