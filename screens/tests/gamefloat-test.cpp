// Float in World (gamefloat.h): when a panel set to it shows inside a game, and when its controls are
// left to the game.
#include "../gamefloat.h"

#include <cstdio>

int main() {
    int failed = 0;
    auto check = [&](const char *what, bool ok) {
        std::printf("%s %s\n", ok ? "ok" : "FAIL", what);
        failed += !ok;
    };
    using namespace gamefloat;
    check("a VR game is a game, paused or not", VrGameOn(true, true, -1) && VrGameOn(true, false, -1));
    check("no game: not one, whatever the pause", !VrGameOn(false, false, -1) && !VrGameOn(false, true, -1));
    check("a pause just after its game (its next scene loads, or the relay is about to resume): still one",
          VrGameOn(false, true, 0) && VrGameOn(false, true, 5000));
    check("...the relay's 5 s wait fits in it", kLingerMs > 5000);
    check("...not a pause that goes on", !VrGameOn(false, true, kLingerMs) && !VrGameOn(false, true, 3'600'000));
    check("...nor without a pause: the room's own rules again", !VrGameOn(false, false, 100));

    check("set, in a game: it floats", Floats(true, true, false));
    check("not set, or no game: it doesn't", !Floats(false, true, false) && !Floats(true, false, false));
    check("the hide key hides it with the rest", !Floats(true, true, true));

    check("the dashboard closed: its controls are the game's", LeftToGame(true, false, false));
    check("the dashboard open: it works", !LeftToGame(true, true, false));
    check("held as the dashboard closes: till it's let go", !LeftToGame(true, false, true));
    check("a panel that shows anyway: as ever", !LeftToGame(false, false, false));
    std::printf(failed ? "%d failed\n" : "all passed\n", failed);
    return failed ? 1 : 0;
}
