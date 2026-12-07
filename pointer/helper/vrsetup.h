// SteamVR setting itself up for a game: what the pointer helper tells the relay ("vrsetup 1|0"),
// and when the helper's own hand ray steps aside for the ft_pointer driver's hand controllers.
// Header-only and free of OpenVR, so pointer/tests/vrsetup-test.cpp can drive it.
//
// SteamVR's room setup takes only controllers, and it runs before a game's process does: a game
// launched in a room SteamVR has no bounds for gets "Starting required roomsetup" between the
// launch and its scene app connecting (2026-12-06, 22 s with Light Brigade, while the relay still
// thought no game ran). So while a game is starting (the scene app state is Starting), or room
// setup said it started (VREvent_ChaperoneRoomSetupStarting), the relay makes the hands SteamVR's
// controllers whenever hand tracking is on (input/game_pause.py, update_controllers; user,
// 2026-12-06: "I need to be able to set up the play space while I am in the headset with hand
// tracking enabled").
#pragma once

namespace vrsetup {

// OpenVR's VREvent_ChaperoneRoomSetupStarting and ...Committed (once ...Finished): numbers, since
// the headers' names for them changed.
constexpr unsigned kRoomSetupStarting = 806, kRoomSetupCommitted = 807;

// Room setup that never said it finished (left another way) stops counting after this long.
constexpr double kRoomSetupMax = 600.0;

struct Watch {
    bool roomSetup = false;
    double since = 0;

    // kRoomSetupStarting
    void Started(double now) { roomSetup = true, since = now; }
    // kRoomSetupCommitted, or the dashboard back (room setup was left)
    void Finished() { roomSetup = false; }

    // Whether SteamVR is setting up now. starting: the scene app's state is Starting; inGame: a
    // game runs (Frametop gives way to it), which ends any setup.
    bool Now(bool starting, bool inGame, double now) {
        if (roomSetup && (inGame || now - since > kRoomSetupMax)) roomSetup = false;
        return !inGame && (starting || roomSetup);
    }
};

// Whether Frametop's own hand interaction may run (see "Handoff" at the top of ft-pointer.cpp):
// not with the headset off, not in a game Frametop is paused for (unless the dashboard is open),
// and not while the hands are SteamVR's controllers (the relay's controllers file) outside the
// dashboard: SteamVR's laser from the hand is the one that works there, and two rays from one
// hand would both click.
inline bool HandsAllowed(bool headsetOff, bool inGame, bool dashboardUp, bool framePaused, bool handsAreControllers) {
    return !headsetOff && (!inGame || dashboardUp || !framePaused) && (!handsAreControllers || dashboardUp);
}

}  // namespace vrsetup
