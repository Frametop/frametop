// padmode.h: gamepad mode for a panel starts at the pill's click (after the Steam menu closes, when it
// was open), holds the lasers off while it lasts, and ends on the relay's word, the Steam menu, its
// game or panel going, a pause, a VR game or the controllers going off or put down; our lasers get a moment's grace after it.
//
//   g++ -std=c++17 -Iscreens screens/tests/padmode-test.cpp
#include "padmode.h"

#include <cstdio>
#include <cstring>

using namespace padmode;

static int failures = 0;
#define CHECK(cond)                                                                \
    do {                                                                           \
        if (!(cond)) std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond), ++failures; \
    } while (0)

static bool Is(const char *why, const char *part) { return why && std::strstr(why, part); }

int main() {
    // off: nothing held, no panel, no grace, and a word to leave is no news
    {
        Mode m;
        CHECK(!m.Holds() && m.Panel() == -1 && m.For() == -1 && !m.Grace(0));
        CHECK(m.Tick(false, false, true, Controllers::Used, 0) == nullptr);
        CHECK(!m.Leave(0) && !m.Grace(1));
    }
    // clicked with the Steam menu closed: on at once, and it stays on
    {
        Mode m;
        CHECK(!m.Click(4, false, 100));
        CHECK(m.Holds() && m.Panel() == 4 && m.For() == 4);
        CHECK(m.Tick(false, true, false, Controllers::Used, 5000) == nullptr && m.Panel() == 4);
        // both grips (the relay's word): over, once, with grace for the lasers
        CHECK(m.Leave(6000));
        CHECK(!m.Holds() && m.Panel() == -1 && m.Grace(6000) && m.Grace(6000 + kLaserGraceMs - 1));
        CHECK(!m.Grace(6000 + kLaserGraceMs));
        CHECK(!m.Leave(6001));
    }
    // clicked with the Steam menu open: the lasers are held, but no panel has the pad until it closes
    {
        Mode m;
        CHECK(m.Click(2, true, 0));
        CHECK(m.Holds() && m.Panel() == -1 && m.For() == 2);
        CHECK(m.Tick(true, true, false, Controllers::Used, kCloseWaitMs - 1) == nullptr && m.Panel() == -1);
        CHECK(m.Tick(false, true, false, Controllers::Used, kCloseWaitMs - 1) == nullptr && m.Panel() == 2);
        // ...and the menu opening again (the system button) ends it
        CHECK(Is(m.Tick(true, true, false, Controllers::Used, 9000), "opened"));
        CHECK(!m.Holds() && m.Grace(9000));
    }
    // the Steam menu never closes (no ft-dashpatch): given up, not held for ever
    {
        Mode m;
        m.Click(2, true, 0);
        CHECK(Is(m.Tick(true, true, false, Controllers::Used, kCloseWaitMs), "stayed open"));
        CHECK(!m.Holds() && m.Panel() == -1);
    }
    // its panel goes (the game quit), Frametop pauses, a VR game starts
    {
        Mode m;
        m.Click(7, false, 0);
        CHECK(Is(m.Tick(false, false, false, Controllers::Used, 10), "panel"));
        m.Click(7, false, 20);
        CHECK(!m.Grace(20));   // on again: no grace left over from the last one
        CHECK(Is(m.Tick(false, true, true, Controllers::Used, 30), "paused"));
        CHECK(m.Tick(false, true, false, Controllers::Used, 40) == nullptr && !m.Holds());
    }
    // a second click moves it to that panel
    {
        Mode m;
        m.Click(1, false, 0);
        m.Click(3, false, 10);
        CHECK(m.Panel() == 3);
    }
    // the controllers go off: over once none has been connected for kNoControllersMs (one that drops out
    // for a moment isn't), with grace for the lasers the hands need
    {
        Mode m;
        m.Click(5, false, 100);
        CHECK(m.Tick(false, true, false, Controllers::Off, 100 + kNoControllersMs - 1) == nullptr);
        CHECK(m.Tick(false, true, false, Controllers::Used, 4000) == nullptr);
        CHECK(m.Tick(false, true, false, Controllers::Off, 4000 + kNoControllersMs - 1) == nullptr && m.Panel() == 5);
        const char *why = m.Tick(false, true, false, Controllers::Off, 4000 + kNoControllersMs);
        CHECK(why && !std::strcmp(why, kNoControllers));
        CHECK(!m.Holds() && m.Grace(4000 + kNoControllersMs));
        // the next click starts its own count
        m.Click(5, false, 60000);
        CHECK(m.Tick(false, true, false, Controllers::Off, 60001) == nullptr && m.Holds());
    }
    // off: no controllers is no news
    {
        Mode m;
        CHECK(m.Tick(false, true, false, Controllers::Off, 999999) == nullptr);
    }
    // what the pill says: SteamVR's own mode once it has lasted, and ours above it
    {
        Pill p;
        CHECK(p.Step(false, false, 1000) == Says::Enter);
        CHECK(p.Step(false, true, 2000) == Says::Enter);              // just switched
        CHECK(p.Step(false, false, 2000 + kSteadyMs - 1) == Says::Enter);   // passed in a moment
        CHECK(p.Step(false, true, 3000) == Says::Enter);
        CHECK(p.Step(false, true, 3000 + kSteadyMs) == Says::SteamVR);
        CHECK(p.Step(true, true, 3001 + kSteadyMs) == Says::Leave);
        CHECK(p.Step(false, false, 5000) == Says::SteamVR);
        CHECK(p.Step(false, false, 5000 + kSteadyMs) == Says::Enter);
    }
    // the controllers put down (connected, not in use): over after kPutDownMs, from when they were last used
    {
        Mode m;
        m.Click(5, false, 0);
        CHECK(m.Tick(false, true, false, Controllers::Down, kPutDownMs - 1) == nullptr && m.Holds());
        CHECK(m.Tick(false, true, false, Controllers::Used, kPutDownMs) == nullptr);
        CHECK(m.Tick(false, true, false, Controllers::Down, 2 * kPutDownMs - 1) == nullptr);
        CHECK(Is(m.Tick(false, true, false, Controllers::Down, 2 * kPutDownMs), "put down"));
        CHECK(!m.Holds() && m.Grace(2 * kPutDownMs));
    }
    // a game to play: an app's panel, a remote display, or the desktop with a game on it, shown
    {
        const Panel app{true, true}, remote{true, false, true}, game{true, false, false, true}, desk{true};
        CHECK(HasGame(app) && HasGame(remote) && HasGame(game) && !HasGame(desk) && !HasGame(Panel{}));
        CHECK(!HasGame(Panel{false, true, true, true}));   // the game closed, its panel hidden
        CHECK(Offered(app, false) && Offered(app, true));
        CHECK(!Offered(remote, false) && Offered(remote, true) && !Offered(game, false) && Offered(game, true));
        CHECK(!Offered(desk, true));
    }
    // SteamVR's own Gamepad mode takes our lasers for a game only: the controllers', or the theater's
    {
        CHECK(!SteamVRHolds(false, true, true, true));
        CHECK(!SteamVRHolds(true, false, true, false));   // bare hands: SteamVR went into it by itself
        CHECK(!SteamVRHolds(true, true, false, false));   // ...with the controllers, after a restart: no game
        CHECK(SteamVRHolds(true, true, true, false));
        CHECK(SteamVRHolds(true, false, false, true));
    }
    if (failures) return std::printf("padmode-test: %d failed\n", failures), 1;
    std::printf("padmode-test: ok\n");
    return 0;
}
