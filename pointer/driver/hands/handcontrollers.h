// The two hand controllers: what each shows, from ft-hands' skeleton, the finger chords and the
// button map (pointer/driver/hands/README.md). Runs on vrserver's frame (Provider::RunFrame).
//
// A hand controller is in SteamVR while (user, 2026-12-06: "Always on works"):
//   - hand controllers are on: $XDG_RUNTIME_DIR/frametop-hands/controllers exists (the input
//     relay writes it while HANDS_CONTROLLERS is on, input/game_pause.py, update_controllers);
//   - hand tracking runs, or ran and stopped (tracking.h: one comes only once tracking runs, slow
//     to say so since ft-hands' frames come in bursts while it starts; parked or stopped, it
//     stays, out of range, so a headset taken off and put on moves no hand role);
//   - no real controller is in that hand (held.h: picked up takes the side, put down gives it
//     back).
// A hand on a real keyboard, or one Frametop's pointer quiets (typinggate.h), is out of range too,
// with nothing pressed: no laser.
// A hand lost from view keeps its controller, out of range, with nothing pressed after
// ChordParams::lost_s. A side connects or goes at most once in kMinFlipS: each moves a hand role.
// After kFlipsStop role changes they stay as they are until SteamVR restarts.
#pragma once

#include "../../../conf/fttaps.h"
#include "../../../hands/include/fh_hands.h"
#include "../../../hands/include/fh_shm.hpp"
#include "buttonlink.h"
#include "gamepose.h"
#include "handdevice.h"
#include "held.h"
#include "heldpose.h"
#include "motion.h"
#include "palmup.h"
#include "rayaim.h"
#include "scrolllink.h"
#include "touch.h"
#include "tracking.h"
#include "typinggate.h"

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
        Lowered lowered;   // outside a VR game a lowered hand's chords are quiet (chords.h)
        StickTracker stick;
        HandState state;
        HandController ctl;
        PoseMotion motion;          // its velocity and frame age for SteamVR (motion.h)
        bool scrolling = false;    // the three-finger scroll holds its aim still (chords.h)
        Pose scrollRaw;            // ... at this
        int scrollId = 0;          // ... its number for ft-screens (scrolllink.h)
        bool heldAim = false;       // its aim is a game's held aim (rayaim.h, Held), not the ray
        double seenAt = -1e9;       // monotonic seconds of its last frame
        bool otherHeld = false;     // a real controller of this side is in this hand (held.h)
        double flippedAt = -1e9;    // when it last connected or went
        int logged = 0;             // the held chord last logged
        bool palmUp = false;        // its palm toward the eyes (palmup.h)
        bool menuChord = false;     // the chord held now began palm up in a game: the Steam button
        int lastHeld = 0;           // the chord held at the last update
        bool typing = false;        // typing holds it back, or the pointer quiets it (typinggate.h): out of range, nothing pressed
    };

    void CheckGate(double now);
    void Aim(Side &s, double now);
    void Connect(Side &s, double now);
    void CheckMap(double now);
    void CheckConf(double now);
    void CheckTaps(const std::map<std::string, std::string> &conf);
    void CheckGamePose(double now);
    // The held aim's trim for a hand: the running game's own (gamepose.h), else frametop.conf's.
    const PoseTrim &TrimFor(bool right) const { return games_.pose().found ? games_.pose().hand[right ? 1 : 0] : trim_; }
    void CheckTyping(double now);
    void CheckTaken(double now);
    void SendButtons(Side &s, double now);
    void ReadHands(double now);
    void CheckOtherControllers(double now);
    void Press(Side &s, int held, bool tapped, const Pose &head, double t);

    // A real controller, as the held check last looked it up (once a second).
    struct Other {
        int side = -1;   // -1: not a controller of a side (or not a real one); 2: either side
        HeldDetector held[2];
    };

    fh::ShmFile hands_;
    uint64_t seq_ = 0;
    TrackerWatch tracker_;
    bool gameAim_ = false;   // $XDG_RUNTIME_DIR/frametop-hands/game-aim: a game has the view
    bool inGame_ = false;    // .../in-game: a VR game runs (the dashboard may be open)
    bool guide_ = false;     // .../pose-guide: the Hands page shows the pose guide (held aim everywhere)
    TypingGate typing_;      // .../typing: the hands the pointer helper's typing guard holds back or quiets
    PoseTrim trim_;          // frametop.conf's HANDS_GAME_* (heldpose.h)
    GamePoseWatch games_;    // the running game's own trims, which replace trim_ (gamepose.h)
    TouchSettings touch_;    // frametop.conf's HANDS_TOUCH_MEET (touch.h)
    double scrollRate_ = 1;  // frametop.conf's POINTER_RAY_SCROLL: the three-finger scroll's speed, -1 inverted
    ft_taps::Distances taps_[ft_taps::kFingers];   // frametop.conf's HANDS_TAP_* (conf/fttaps.h), for the chords
    ScrollLink scrollLink_;
    ButtonLink buttonLink_;   // the chords' buttons, to the pointer helper for Frametop's own mappings, and .../taken
    RayAim aim_;   // the controllers' aim: Frametop's hand ray (rayaim.h)
    bool tracking_ = false, frozen_ = false;
    Other others_[vr::k_unMaxTrackedDeviceCount];
    double othersLookedAt_ = -1e9;
    int opens_ = -1;
    Side side_[2] = {Side(false), Side(true)};
    ButtonMap map_ = ParseButtonMap("");
    bool gate_ = false;
    double gateAt_ = -1e9, typingAt_ = -1e9, takenAt_ = -1e9, mapAt_ = -1e9, othersAt_ = -1e9, confAt_ = -1e9, gamePoseAt_ = -1e9;
    int64_t mapMtime_ = -1;     // ns: a same-second rewrite (a Settings slider's next step) still counts
    off_t mapSize_ = -1;
    int64_t confMtime_ = -1;
    off_t confSize_ = -1;
};

}  // namespace fthand
