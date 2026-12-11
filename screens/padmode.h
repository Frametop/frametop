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
// its panel goes, when Frametop pauses or a VR game starts, and when the last of the wearer's controllers
// goes off (kNoControllersMs): they're the pad, and with bare hands nothing else would leave it.
#pragma once

#include <cstdint>

namespace padmode {

// SteamVR's own Gamepad mode keeps our lasers off only while there is a pad in it to keep: the wearer's
// controllers are in use, or a game is in SteamVR's theater. SteamVR also goes into that mode by itself (as
// the headset goes on, or the Steam menu closes) and leaves it once something points at a panel that takes a
// laser. With bare hands our panels took none because of the mode, so each waited on the other until the
// wearer opened the Steam menu (user, 2026-12-10: "after putting the headset on, I have to open the steam
// menu before the hand tracking lasers come online").
inline bool SteamVRHolds(bool gamepadMode, bool controllersInUse, bool theaterGame) {
    return gamepadMode && (controllersInUse || theaterGame);
}

constexpr int64_t kCloseWaitMs = 3000;   // the Steam menu open at the click: it closes this soon, or no mode
constexpr int64_t kNoControllersMs = 3000;   // no controller connected this long: over
constexpr const char *kNoControllers = "the controllers went off";   // ...and why, as Tick says it
constexpr int64_t kLaserGraceMs = 3000;  // after it ends: our lasers on whatever SteamVR's mode is (Grace)

class Mode {
public:
    // The pill clicked over `panel`. True when the Steam menu has to close first.
    bool Click(int panel, bool menuOpen, int64_t nowMs) {
        panel_ = panel, waiting_ = menuOpen, sinceMs_ = controllersMs_ = nowMs, endedMs_ = -1;
        return menuOpen;
    }
    // The relay's word, or a command: over now. False when it wasn't on.
    bool Leave(int64_t nowMs) { return End(nowMs); }
    // Each tick. `panelThere`: its panel is still shown. `blocked`: paused, or a VR game runs.
    // `controllers`: one that someone holds is connected. Why it ended just now, or null.
    const char *Tick(bool menuOpen, bool panelThere, bool blocked, bool controllers, int64_t nowMs) {
        if (panel_ < 0) return nullptr;
        if (controllers) controllersMs_ = nowMs;
        const char *why = nullptr;
        if (blocked) why = "Frametop paused or a VR game started";
        else if (!panelThere) why = "its panel is gone";
        else if (nowMs - controllersMs_ >= kNoControllersMs) why = kNoControllers;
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
    int64_t controllersMs_ = 0;   // a controller was last connected then (the click counts as one)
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
