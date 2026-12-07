// Whether a real controller is in a hand, so that side's hand controller gives it its hand role
// (pointer/driver/hands/README.md, "Picking up a controller"). The rules are UmeFrame's
// HeldDetector (github.com/Minty245/UmeFrame, src/output/controller_handover.h, MIT licence),
// written again here in seconds and doubles:
//   - a controller the hand is seen holding (the palm within kHoldRadius), or one moving with no
//     hand seen (its hand is out of view, or hand tracking is parked), is held;
//   - a held controller stays held until it's put down: it lies still (kRestMove, kRestTurnDeg for
//     kRestS), and then the hand is seen away from it (kAwayS) or not seen at all (kNoHandS);
//   - one that loses tracking stops being held kReleaseS later.
// A hand seen elsewhere while the controller still moves keeps it held: that is often a false find
// or the other hand, and letting go on it flipped one of UmeFrame's testers' held controller 13
// times in 3 minutes. Each flip moves a hand role, and every role change reloads every SteamVR
// app's input bindings (SteamVR refuses the compositor's after about 185, and its lasers and
// dashboard stop working until it restarts), so flips must stay rare.
//
// Header only and free of OpenVR, so pointer/tests/handheld-test.cpp drives it.
#pragma once

#include "../../common/vec3.h"

#include <algorithm>
#include <cmath>

namespace fthand {

constexpr double kHoldRadius = 0.15;   // m: a palm this close to a controller holds it
constexpr double kMovingMps = 0.10;    // a controller moving this fast, no hand seen, is in use
constexpr double kRestMove = 0.002;    // m: a controller staying within this ...
constexpr double kRestTurnDeg = 1.0;   // ... and turning less than this ...
constexpr double kRestS = 0.75;        // ... this long lies still
constexpr double kAwayS = 0.3;         // lying still, the hand seen away from it this long: put down
constexpr double kNoHandS = 4.0;       // lying still, no hand seen this long: put down
constexpr double kReleaseS = 1.5;      // held this long after the last sign of it

class HeldDetector {
public:
    // One step. tracked: the controller's pose is good; at, forward: its position and any one of
    // its axes; speed: m/s. palmSeen: this side's hand is tracked now, its palm at `palm`.
    bool Update(double now, bool tracked, md::Vec3 at, md::Vec3 forward, double speed, bool palmSeen, md::Vec3 palm) {
        const bool held = now < heldUntil_;
        bool resting = false;
        if (tracked) {
            const double cosTurn = std::clamp(md::Dot(md::Normalize(forward), md::Normalize(anchorDir_)), -1.0, 1.0);
            const double turned = std::acos(cosTurn) * 180.0 / M_PI;
            if (!anchored_ || md::Length(at - anchor_) > kRestMove || turned > kRestTurnDeg) {
                anchor_ = at, anchorDir_ = forward, anchorAt_ = now, anchored_ = true;
            }
            resting = now - anchorAt_ >= kRestS;
        } else {
            anchored_ = false;
        }
        bool near = false;
        if (tracked) {
            if (palmSeen) near = md::Length(palm - at) < kHoldRadius || (held && !resting);
            else if (held) near = !resting || now - anchorAt_ < kNoHandS;
            else near = speed > kMovingMps;
        }
        if (near) heldUntil_ = now + kReleaseS;
        else if (resting && !palmSeen) heldUntil_ = now;   // put down, no hand about: the hand takes its side now
        else if (resting) heldUntil_ = std::min(heldUntil_, now + kAwayS);   // put down, the hand seen away
        return now < heldUntil_;
    }

private:
    double heldUntil_ = -1e9, anchorAt_ = 0;
    md::Vec3 anchor_{}, anchorDir_{0, 0, 1};
    bool anchored_ = false;
};

}  // namespace fthand
