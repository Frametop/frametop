// Turns a tracked hand into what the drivers send: pinches, aim ray, buttons. One per hand.
#pragma once
#include <cstdint>
#include <vector>
#include "common/config.h"
#include "gestures/gestures.h"
#include "output/aim_pin.h"
#include "output/packet.h"

namespace fht {

class HandProcessor {
public:
    explicit HandProcessor(Side side) : side_(side) {}
    void configure(const Config& c);
    // `head`: HMD pose in the same frame as the hand's joints (identity when joints are head-relative).
    HandFrame process(const HandState& hand, const Pose& head);
    // The head pose in the room for the next process() (for the laser's shoulder estimate); valid = false without.
    // The passthrough gesture (both hands, trackerd): from the last process(), whether this hand makes the dashboard's
    // open-palm pinch (palm towards you, hand open, index pinched; the dashboard's angle and openness, whatever
    // dashboard_gesture / dashboard_hand say). block_dashboard: while both hands do it, the dashboard gesture
    // doesn't fire (one-hand dashboard, two-hand passthrough).
    bool palm_pinch() const { return palm_pinch_; }
    void block_dashboard(bool on) { dashboard_blocked_ = on; }
    void set_room_head(bool valid, const Pose& room_head) {
        aim_.set_room_head(valid, room_head);
        room_valid_ = valid;
        room_head_ = room_head;
    }

private:
    Side side_;
    PinchSettings pinch_s_;
    PinchDetector index_;
    // Meta's heuristic pinch for index, middle, ring and little fingers (pinch_mode = meta, the default).
    bool meta_pinch_ = true;
    bool hybrid_pinch_ = false;     // pinch_mode = hybrid: index/middle starts also need the model's PinchStart
    bool hybrid_on_[2] = {};        // index, middle
    int64_t ml_start_until_[2] = {};  // the model's (Middle)PinchStart counts until then
    int hybrid_window_ms_ = 400;      // ... this long after the model said it
    int dashboard_gap_ms_ = 300;      // tracking gaps the dashboard gesture survives
    int64_t last_tracked_ns_ = 0;
    MetaPinch meta_[4];
    AimRay aim_;
    AimPin pin_;  // click pinning (aim_pin)
    bool room_valid_ = false;
    Pose room_head_{};
    DashboardGesture dashboard_;
    DashboardSettings dash_s_;
    bool palm_pinch_ = false, dashboard_blocked_ = false;
    float other_on_ = 0.85f;
    float grip_on_ = 0.7f;
public:
    // From the last process(): what just started or stopped and why (for the tracker's log), e.g. "click (thumb tap)".
    std::vector<const char*> notes;
    struct Stats {
        int frames = 0, armed_frames = 0, clicks = 0, gestures = 0;
    } stats;  // since last read (for the tracker's log)
private:
    // Games and SteamVR Home often turn the pinch amount into a click with their own threshold (around half).
    // When set, the amount only goes above half while our own detector says "pinch", so pinch_on rules everywhere.
    bool value_follows_click_ = true;
    float value_max_unclicked_ = 0.1f;  // the SteamVR dashboard clicks well below half
    int system_pulse_ms_ = 120;
    int64_t system_until_ = 0;
    // Microgestures -> wire::Gestures bits, each held for gesture_hold_ms_. gesture_bit_[g]: the bit for Meta's
    // MicrogestureType g (from settings: thumb_tap / swipe_to_tip ... = a, up, down, left, right or none).
    int gesture_hold_ms_ = 75;   // thumb tap: how long its button is held (Minty's tuning, 2026-11-24)
    int swipe_hold_ms_ = 300;    // swipes: how long the stick is held over (Minty's tuning, 2026-11-24)
    uint8_t last_swipe_bit_ = 0;
    bool tap_is_trigger_ = true;  // thumb_tap = trigger: a tap also clicks the index pinch (trigger)
    int tap_after_pinch_ms_ = 600;  // a tap this soon after an index pinch is the same movement: no second click
    int tap_after_swipe_ms_ = 400;  // no taps this soon after a swipe (the thumb coming back)
    int64_t last_swipe_ns_ = INT64_MIN / 2;
    int64_t last_pinch_ns_ = INT64_MIN / 2;  // last frame the index pinch rule was clicked
    int64_t tap_click_until_ = 0;
    bool pointing_ = false;       // hysteresis state of the pointing pose
    uint8_t prev_buttons_ = 0, prev_gestures_ = 0;
    float point_index_on_ = 0.90f, point_curl_on_ = 0.6f;
    uint8_t gesture_bit_[10] = {};
    int64_t gesture_until_[8] = {};
};

}  // namespace fht
