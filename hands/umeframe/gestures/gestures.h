// Backend-independent hand gestures: pinch, aim ray (laser pointer) and the dashboard gesture.
// All inputs are in the HMD's tracking space; the head pose is passed in alongside each hand.
#pragma once
#include <cstdint>

#include "common/config.h"
#include "fht/hand.h"
#include "gestures/one_euro.h"

namespace fht {

// ---------------------------------------------------------------- Pinch
struct PinchSettings {
    // Gap between the thumb and index fingertips (center distance minus both tip radii, ~14 mm).
    float closed_m = 0.005f;    // gap for strength 1
    float open_m = 0.040f;      // ... for strength 0
    float on = 0.90f;           // click starts above this strength (gap < ~8.5 mm, tips ~22 mm apart)
    float off = 0.60f;          // click ends below this strength (gap > ~19 mm)
    int debounce_ms = 60;       // two tracking frames
    // Optional, simpler: thumb-tip to index-tip distance in mm (as fht-trackerd logs it, "thumb-index NN mm")
    // that starts / ends a click. 0 = use on/off strengths above. The pinch amount is unaffected.
    float click_mm = 0, release_mm = 0;
    // Smoothing of the thumb-index distance (One Euro; distances don't change when the head turns, so this is
    // safe to do here even though positions are smoothed in the drivers). min cutoff <= 0 = off.
    float smooth_min_cutoff_hz = 0.0f, smooth_beta = 10.0f;  // config default: 6 Hz
    static PinchSettings from(const Config& c);
};

struct PinchResult {
    float strength = 0;   // 0-1
    bool click = false;   // debounced, with hysteresis
    bool pressed = false; // true on the frame the click starts
    bool released = false;
};

class PinchDetector {
public:
    explicit PinchDetector(PinchSettings s = {}) : s_(s) {}
    void set_settings(PinchSettings s) { s_ = s; }
    void reset() { click_ = false; pending_ = false; filter_.reset(); }
    PinchResult update(const HandState& hand);

    static float strength(const HandState& hand, const PinchSettings& s);
    // Thumb tip to any fingertip (IndexTip, MiddleTip, RingTip, LittleTip).
    static float strength(const HandState& hand, Joint finger_tip, const PinchSettings& s);

private:
    PinchSettings s_;
    bool click_ = false;
    bool pending_ = false;      // a state change is waiting out the debounce
    int64_t pending_since_ = 0;
    OneEuroFilter filter_;
};

// ---------------------------------------------------------------- Meta's heuristic pinch
// As Meta's tracker does it (from our study of its behaviour): the closest distance d between the
// thumb's last bone and the finger's last bone; strength s = 1 - smoothstep(d / 20 mm), smoothed f = 0.9 s + 0.1 f;
// starts when f > 0.2 (~14 mm) or f jumps over 10x, ends when f falls under a ninth of last frame's (~20 mm).
struct MetaPinchSettings {
    float range_mm = 20.0f;  // strength 0 from this distance on
    float start = 0.2f;      // smoothed strength that starts a pinch
    float keep = 0.9f;       // weight of the new frame in the smoothing
    static MetaPinchSettings from(const Config& c);
};

class MetaPinch {
public:
    explicit MetaPinch(MetaPinchSettings s = {}) : s_(s) {}
    void set_settings(MetaPinchSettings s) { s_ = s; }
    void reset() { f_ = 0; click_ = false; }
    // finger_tip: IndexTip, MiddleTip, RingTip or LittleTip. strength = the smoothed f (0-1).
    PinchResult update(const HandState& hand, Joint finger_tip);
    // Closest distance (meters) between the thumb's and the finger's last bones, each sampled at 5 points.
    static float bone_distance(const HandState& hand, Joint finger_tip);

private:
    MetaPinchSettings s_;
    float f_ = 0;
    bool click_ = false;
};

// ---------------------------------------------------------------- Aim ray
struct AimSettings {
    Vec3 shoulder_offset{0.17f, -0.18f, 0.05f};  // head space, for the right hand; x is mirrored for the left
    float hand_blend = 0.2f;   // 0 = shoulder->hand, 1 = wrist->index knuckle
    // Body estimate (with the room head pose): the shoulders turn with the body, not the head. The body follows
    // the head's yaw once it's more than body_follow_deg away, and drifts back behind it over body_follow_s.
    // body_follow_deg <= 0 = shoulders fixed to the head's yaw.
    float body_follow_deg = 25, body_follow_s = 1.5f;
    // The neck point the head turns about, from the head's center (meters down, back): shoulders hang off it.
    float neck_down = 0.10f, neck_back = 0.09f;
    OneEuroParams filter{0.6f, 1.5f, 1.0f};
    static AimSettings from(const Config& c);
};

class AimRay {
public:
    explicit AimRay(AimSettings s = {});
    void set_settings(AimSettings s);
    void reset();
    // The head pose in the room for the next update (joints stay head-relative): gives the shoulders gravity
    // (looking up/down doesn't swing them) and a body that doesn't turn with every head turn.
    void set_room_head(bool valid, const Pose& room_head) { room_valid_ = valid, room_head_ = room_head; }
    // Returns the aim pose: position = ray origin, -Z = ray direction.
    Pose update(const HandState& hand, const Pose& head);

    static Vec3 shoulder_position(Side side, const Pose& head, const AimSettings& s);
    // Shoulder in head space from the room head pose set with set_room_head (updates the body estimate).
    Vec3 room_shoulder(Side side, int64_t ts);

private:
    AimSettings s_;
    OneEuroVec3 origin_f_, dir_f_;
    bool room_valid_ = false, body_ok_ = false;
    Pose room_head_{};
    Vec3 body_fwd_{0, 0, -1};  // room, horizontal
    int64_t body_ts_ = 0;
};

// ---------------------------------------------------------------- Dashboard
struct DashboardSettings {
    bool enabled = true;
    int hand = 2;                 // 0 = left, 1 = right, 2 = either
    float palm_angle_deg = 35;
    float min_openness = 0.7f;
    int hold_ms = 250;
    static DashboardSettings from(const Config& c);
};

// Palm towards the eyes with the other fingers open = "armed" (hide the laser pointer, show a hint).
// A pinch held for hold_ms while armed fires once.
class DashboardGesture {
public:
    explicit DashboardGesture(DashboardSettings s = {}) : s_(s) {}
    void set_settings(DashboardSettings s) { s_ = s; }
    void reset() { armed_ = false; holding_ = false; fired_ = false; }
    // Returns true on the frame the dashboard should toggle.
    bool update(const HandState& hand, const Pose& head, const PinchResult& pinch);
    bool armed() const { return armed_; }

    // 0 = fist, 1 = flat, from middle, ring and little fingers (the index is busy pinching).
    static float openness(const HandState& hand);
    static bool palm_faces(const HandState& hand, const Pose& head, float max_angle_deg);

private:
    bool applies_to(Side side) const;
    DashboardSettings s_;
    bool armed_ = false;
    bool holding_ = false;
    bool fired_ = false;
    int64_t hold_start_ = 0;
};

struct TwoHandPinchSettings {
    bool enabled = true;
    int start_window_ms = 150;  // both pinches must start at most this far apart
    int hold_ms = 333;          // then held this long
    float max_move_m = 0.05f;   // with neither wrist moving more than this (from where it was when both pinched)
    static TwoHandPinchSettings from(const Config& c);
};

// Both hands' open-palm pinches (the dashboard's pinch, palms towards you) made together and held still: fires once
// (the passthrough toggle). The pinches have to start together, so pinching one hand after the other doesn't count;
// moving either hand cancels it. Fires again only after a hand lets go.
class TwoHandPinch {
public:
    explicit TwoHandPinch(TwoHandPinchSettings s = {}) : s_(s) {}
    void set_settings(TwoHandPinchSettings s) { s_ = s; }
    // pinch: that hand is tracked and makes the pinch. Returns true on the frame it fires.
    bool update(int64_t t_ns, bool left_pinch, const Vec3& left_wrist, bool right_pinch, const Vec3& right_wrist);
    // Both pinches started together and are still held (until a hand lets go, fired or not): this is the two-hand
    // gesture, so the one-hand dashboard gesture should stand down.
    bool engaged() const { return engaged_; }

private:
    TwoHandPinchSettings s_;
    bool was_[2] = {false, false};
    int64_t start_[2] = {0, 0};
    bool holding_ = false, spent_ = false, engaged_ = false;
    int64_t hold_from_ = 0;
    Vec3 at_[2]{};
};

}  // namespace fht
