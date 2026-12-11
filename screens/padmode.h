// Exclusive gamepad mode for a Frametop panel (vrgamepad.cpp): when it's on, for which panel, and what ends it.
// Pure, tested by screens/tests/padmode-test.cpp.
//
// It is Frametop's own (user, 2026-11-27: "Pressing both grip buttons does not take us out of gamepad
// mode", and the card SteamVR's dimmed dashboard showed "floats in front of us"). Until then the pill had
// SteamVR's dashboard dim on a tab of ours, which bought nothing: through all of that Gamepad mode SteamVR's
// input focus was the panel clicked last, exactly as with the dashboard closed (headset, 2026-11-27: mode
// 2, no pid for VR input, Steam Input 769, frametop.app.200 on top, both ways). What makes the controllers
// a pad is ft-screens leaving the laser alone on every panel (Holds) while the input relay reads them raw.
//
// A click on the pill starts it. With the Steam menu open, SteamVR lasers everything whatever our panels
// ask, so the mode waits for the menu to close (ft-dashpatch closes it) and gives up after kCloseWaitMs.
// It ends when the relay says so (both grips squeezed, or the mouse used), when the Steam menu opens, when
// its panel goes or no game is there (HasGame), when Frametop pauses or a VR game starts, and when the
// wearer's controllers go off (kNoControllersMs) or are put down (kPutDownMs): they're the pad, and with
// bare hands nothing else would leave it. What the pill needs to show is what either mode needs to hold the
// lasers (user, 2026-12-10, stuck in SteamVR's after a restart: "the same conditions that allow the
// exclusive gamepad mode to show how to leave ... should be required for gamepad mode to be enabled. ... If
// no game is running, exclusive gamepad mode should release").
#pragma once

#include <cstdint>

namespace padmode {

// The panel typing goes to, or the mode's.
struct Panel {
    bool visible = false;
    bool app = false;       // a gamescope app's (a game Steam started), not Steam's own window
    bool remote = false;    // another computer's: what runs there can't be seen, so it counts as a game
    bool deskGame = false;  // the desktop's, with a game on it (ondesktop.h)
};
inline bool HasGame(const Panel &p) { return p.visible && (p.app || p.remote || p.deskGame); }
// The pill shows over it: over an app's always, over the others with the Steam menu open.
inline bool Offered(const Panel &p, bool menuOpen) { return HasGame(p) && (p.app || menuOpen); }

// SteamVR's own Gamepad mode keeps our lasers off only while there is a game for its pad: one in SteamVR's
// theater, or one the wearer's controllers are in use for (`game`: the pill is over it, saying how to leave,
// or Steam's Remote Play streams it). SteamVR also goes into that mode by itself (as
// the headset goes on, or the Steam menu closes) and leaves it once something points at a panel that takes a
// laser. With bare hands our panels took none because of the mode, so each waited on the other until the
// wearer opened the Steam menu (user, 2026-12-10: "after putting the headset on, I have to open the steam
// menu before the hand tracking lasers come online"). With the controllers it went into it after a restart
// too, and they were no pointer, with no game and no pill to say so (the same day).
inline bool SteamVRHolds(bool gamepadMode, bool controllersInUse, bool game, bool theaterGame) {
    return gamepadMode && ((controllersInUse && game) || theaterGame);
}

// The wearer's controllers: none connected, none in use (on the desk, or in a lap, still and untouched), or used.
enum class Controllers { Off, Down, Used };

constexpr int64_t kCloseWaitMs = 3000;   // the Steam menu open at the click: it closes this soon, or no mode
constexpr int64_t kNoControllersMs = 3000;   // no controller connected this long: over
constexpr const char *kNoControllers = "the controllers went off";   // ...and why, as Tick says it
constexpr int64_t kPutDownMs = 10000;   // connected but not in use this long: over (a cutscene's pause isn't)
constexpr int64_t kLaserGraceMs = 3000;  // after it ends: our lasers on whatever SteamVR's mode is (Grace)

class Mode {
public:
    // The pill clicked over `panel`. True when the Steam menu has to close first.
    bool Click(int panel, bool menuOpen, int64_t nowMs) {
        panel_ = panel, waiting_ = menuOpen, sinceMs_ = connectedMs_ = usedMs_ = nowMs, endedMs_ = -1;
        return menuOpen;
    }
    // The relay's word, or a command: over now. False when it wasn't on.
    bool Leave(int64_t nowMs) { return End(nowMs); }
    // Each tick. `game`: its panel is still shown, with a game (HasGame). `blocked`: paused, or a VR game
    // runs. Why it ended just now, or null.
    const char *Tick(bool menuOpen, bool game, bool blocked, Controllers controllers, int64_t nowMs) {
        if (panel_ < 0) return nullptr;
        if (controllers != Controllers::Off) connectedMs_ = nowMs;
        if (controllers == Controllers::Used) usedMs_ = nowMs;
        const char *why = nullptr;
        if (blocked) why = "Frametop paused or a VR game started";
        else if (!game) why = "its game or its panel is gone";
        else if (nowMs - connectedMs_ >= kNoControllersMs) why = kNoControllers;
        else if (nowMs - usedMs_ >= kPutDownMs) why = "the controllers were put down";
        else if (waiting_ && !menuOpen) waiting_ = false;
        else if (waiting_ && nowMs - sinceMs_ >= kCloseWaitMs) why = "the Steam menu stayed open";
        else if (!waiting_ && menuOpen) why = "the Steam menu opened";
        if (why) End(nowMs);
        return why;
    }
    // The panel with the pad, -1 for none (and while the Steam menu still closes).
    int Panel() const { return waiting_ ? -1 : panel_; }
    // The panel it is on or starting for, -1 for none.
    int For() const { return panel_; }
    // No laser of ours on any panel: the controllers are the pad's, or about to be.
    bool Holds() const { return panel_ >= 0; }
    // Just over: our lasers come on though SteamVR may still say Gamepad mode. SteamVR goes back to its
    // laser when a controller points at a panel that takes one, and ours only take one outside its
    // Gamepad mode (vr.cpp's LasersByMode), so without this the two would wait on each other.
    bool Grace(int64_t nowMs) const { return endedMs_ >= 0 && nowMs - endedMs_ < kLaserGraceMs; }

private:
    bool End(int64_t nowMs) {
        if (panel_ < 0) return false;
        panel_ = -1, waiting_ = false, endedMs_ = nowMs;
        return true;
    }
    int panel_ = -1;
    bool waiting_ = false;  // for the Steam menu to close
    int64_t sinceMs_ = 0;   // the click
    int64_t connectedMs_ = 0, usedMs_ = 0;   // a controller was last connected, in use then (the click counts)
    int64_t endedMs_ = -1;  // -1: never, or on again since
};

// What the pill says. `ours`: our mode is on or starting. `steamvr`: SteamVR has a controller in its own
// gamepad mode, which one squeezed grip switches and our mode knows nothing of (user, 2026-12-10: "The pill
// above the display doesn't update with the state of the controllers"). Steady for kSteadyMs: it can pass in
// a moment.
enum class Says { Enter, Leave, SteamVR };
constexpr int64_t kSteadyMs = 400;
class Pill {
public:
    Says Step(bool ours, bool steamvr, int64_t nowMs) {
        if (steamvr != was_) was_ = steamvr, sinceMs_ = nowMs;
        if (nowMs - sinceMs_ >= kSteadyMs) steady_ = steamvr;
        return ours ? Says::Leave : steady_ ? Says::SteamVR : Says::Enter;
    }

private:
    bool was_ = false, steady_ = false;
    int64_t sinceMs_ = 0;
};

}  // namespace padmode
