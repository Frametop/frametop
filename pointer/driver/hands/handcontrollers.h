// The two hand controllers: what each shows, from ft-hands' skeleton, the finger chords and the
// button map (pointer/driver/hands/README.md). Runs on vrserver's frame (Provider::RunFrame).
//
// A hand controller is in SteamVR while:
//   - the input relay wants them: $XDG_RUNTIME_DIR/frametop-hands/controllers exists, which it
//     writes while Frametop is paused, a VR game runs and HANDS_CONTROLLERS=1
//     (input/game_pause.py);
//   - its hand has been seen since then;
//   - no other controller of that side is in that hand: one tracked within 15 cm of the palm
//     takes the side back (and keeps it until it's 22 cm away), as a Frame controller picked up.
// A hand lost for a moment keeps its controller, out of range, with nothing pressed after
// ChordParams::lost_s.
#pragma once

#include "../../../hands/include/fh_hands.h"
#include "../../../hands/include/fh_shm.hpp"
#include "handdevice.h"

#include <string>
#include <sys/types.h>

namespace fthand {

class HandControllers {
public:
    HandControllers() : hands_("hands", FH_HANDS_MAGIC, sizeof(fh_hands_t)) {}

    // Adds both devices to SteamVR (from Provider::Init).
    void Add();
    void RunFrame();

private:
    struct Side {
        Side(bool right) : device(right) {}
        HandDevice device;
        ChordTracker chords;
        StickTracker stick;
        HandState state;
        HandController ctl;
        bool seen = false;          // seen since the relay asked for the controllers
        double seenAt = -1e9;       // monotonic seconds of its last frame
        bool otherHeld = false;     // another controller of this side is in this hand
        int logged = 0;             // the held chord last logged
    };

    void CheckGate(double now);
    void CheckMap(double now);
    void ReadHands(double now);
    void CheckOtherControllers(double now);
    void Press(Side &s, int held, bool tapped, const Pose &head, double t);

    fh::ShmFile hands_;
    uint64_t seq_ = 0;
    int opens_ = -1;
    Side side_[2] = {Side(false), Side(true)};
    ButtonMap map_ = ParseButtonMap("");
    bool gate_ = false;
    double gateAt_ = -1e9, mapAt_ = -1e9, othersAt_ = -1e9;
    time_t mapMtime_ = -1;
    off_t mapSize_ = -1;
};

}  // namespace fthand
