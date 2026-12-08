// Who owns each hand in SteamVR: the tracked hand or a controller. Used by the SteamVR drivers; no OpenVR here, so
// it can be tested on its own.
//
// The rule: the Frame decides, because only the Frame sees the real controllers. Its driver checks each controller
// against the tracked palm (HeldDetector) and tells the tracker, which relays it to the PC in the hand packets. The
// PC follows that report; its own copies of the controllers come from Steam Link and freeze once the Frame's hand
// takes its role back, so it doesn't check them (unless pc_detect_controllers is on, for controllers on the PC).
//
// Over Steam Link: Steam Link makes one PC device per hand role, from whatever holds that role on the Frame when it
// first looks, and never replaces it; it refuses our hands ("Unsupported controller type fht_hand"), and that side is
// then dead on the PC for the session. streaming_hands = frame (default) accepts that: the Frame's own windows work
// by hand, and a controller turned on after the stream started won't reach the PC. streaming_hands = controllers:
// while streaming (kPcStreaming) the Frame's driver keeps its hands out of a role until the PC has that side's
// controller (kPcHasController). Steam Link's own
// Quest hand tracking avoids all this with one device per hand that switches between controller and hand data
// ("Switched active controller driver"); we can't, since the PC's controllers are Steam Link's.
#pragma once
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

#include "fht/math.h"

namespace fht {

using HandoverClock = std::chrono::steady_clock;

struct HeldSettings {
    float hold_radius_m = 0.15f;  // palm this close to the controller = holding it
    float moving_mps = 0.10f;     // controller moving this fast while its hand isn't seen = in use
    int release_ms = 1500;        // the hand takes its side back this long after the controller is put down
    // A held controller stays held while its hand isn't seen (the tracker pauses a hand that holds a controller, so
    // it's usually not seen), until the controller rests: within rest_mm and rest_deg for rest_ms, as when put down.
    // A controller in a hand never stays that still for long.
    float rest_mm = 2.0f, rest_deg = 1.0f;
    int rest_ms = 750;
    // A resting controller isn't released on its own: a controller held very still (aiming, watching) rests too, and
    // releasing it flipped a tester's game to the hands (2026-12-01). Resting, the tracker looks for that hand
    // (looking()): seen away from the controller for away_ms = put down; seen at it = still held; not seen for
    // rest_no_hand_ms of rest = put down (the hands are out of view, so it doesn't matter who has the side).
    int away_ms = 300;
    int rest_no_hand_ms = 4000;
};

// One side: is a controller in this hand?
class HeldDetector {
public:
    void set(const HeldSettings& s) { s_ = s; }
    // `controller`: a controller for this side exists with a valid pose. `palm_seen`: the tracked hand is in view.
    // `controller_dir`: any axis of the controller (for the resting check; zero = position only).
    bool update(HandoverClock::time_point now, bool controller, Vec3 controller_pos, Vec3 controller_vel,
                bool palm_seen, Vec3 palm, Vec3 controller_dir = {}) {
        bool held = now < held_until_;
        bool resting = false;
        if (controller) {
            float turned = 0;
            if (length(controller_dir) > 0.5f && length(anchor_dir_) > 0.5f)
                turned = std::acos(std::clamp(dot(normalize(controller_dir, {0, 0, 1}), normalize(anchor_dir_, {0, 0, 1})),
                                              -1.0f, 1.0f)) * 57.2958f;
            if (!anchor_ok_ || distance(controller_pos, anchor_) > s_.rest_mm * 0.001f || turned > s_.rest_deg) {
                anchor_ = controller_pos;
                anchor_dir_ = controller_dir;
                anchor_t_ = now;
                anchor_ok_ = true;
            }
            resting = now - anchor_t_ >= std::chrono::milliseconds(s_.rest_ms);
        } else {
            anchor_ok_ = false;
        }
        bool near = false;
        if (controller) {
            // A held controller stays held until it's put down (rests), even with a hand seen elsewhere: that is
            // often a false find or the other hand, and letting go on it flipped a tester's held controller 13
            // times in 3 minutes (2026-11-30).
            if (palm_seen) near = distance(palm, controller_pos) < s_.hold_radius_m || (held && !resting);
            else if (held) near = !resting || now - anchor_t_ < std::chrono::milliseconds(s_.rest_no_hand_ms);
            else near = length(controller_vel) > s_.moving_mps;  // in use, and the hand holding it isn't seen
        }
        if (near) held_until_ = now + std::chrono::milliseconds(s_.release_ms);
        else if (resting && !palm_seen) held_until_ = now;  // put down: the hand takes its side back now
        else if (resting) held_until_ = std::min(held_until_, now + std::chrono::milliseconds(s_.away_ms));  // seen away
        looking_ = controller && resting && now < held_until_;
        bool held_now = now < held_until_;
        if (held && !held_now) {  // why it was let go, for the log (tuning the timings)
            int rest_ms = anchor_ok_ ? static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                                            now - anchor_t_).count()) : -1;
            const char* what = !controller ? "the controller lost tracking"
                               : !resting  ? "it stopped counting as held"
                               : palm_seen ? "the hand was seen away from it"
                                           : "no hand was seen";
            std::snprintf(why_, sizeof why_, "%s, after %.1f s lying still", what, rest_ms / 1000.0);
            if (rest_ms < 0) std::snprintf(why_, sizeof why_, "%s", what);
        }
        return held_now;
    }
    // Held but resting: the tracker should look for this hand (it's paused while a controller is held).
    bool looking() const { return looking_; }
    // Why the controller last counted as put down (for the log).
    const char* why() const { return why_; }

private:
    HeldSettings s_;
    HandoverClock::time_point held_until_{}, anchor_t_{};
    Vec3 anchor_{}, anchor_dir_{};
    bool anchor_ok_ = false, looking_ = false;
    char why_[96] = "";
};

}  // namespace fht
