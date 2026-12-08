#include "output/hand_processor.h"

namespace fht {

void HandProcessor::configure(const Config& c) {
    pinch_s_ = PinchSettings::from(c);
    index_.set_settings(pinch_s_);
    // hybrid by default: with Meta's microgesture model running, thumb swipes and jiggles along the finger don't
    // click (Minty, 2026-11-23: with meta they selected whatever a swipe started on); without the model it works as meta.
    std::string pm = c.get_string("pinch_mode", "hybrid");
    meta_pinch_ = pm != "classic";
    hybrid_pinch_ = pm == "hybrid";
    for (auto& m : meta_) m.set_settings(MetaPinchSettings::from(c));
    hybrid_window_ms_ = c.get_int("pinch_hybrid_window_ms", hybrid_window_ms_);
    aim_.set_settings(AimSettings::from(c));
    pin_.set_settings(AimPinSettings::from(c));
    dash_s_ = DashboardSettings::from(c);
    dashboard_.set_settings(dash_s_);
    other_on_ = static_cast<float>(c.get_double("pinch_on", other_on_));
    grip_on_ = static_cast<float>(c.get_double("grip_on", grip_on_));
    system_pulse_ms_ = c.get_int("system_pulse_ms", system_pulse_ms_);
    // Microgestures. Swipe directions are as seen on the right hand; the left hand mirrors left/right.
    gesture_hold_ms_ = c.get_int("microgesture_hold_ms", gesture_hold_ms_);
    swipe_hold_ms_ = c.get_int("swipe_hold_ms", swipe_hold_ms_);
    auto bit = [&](const char* key, const char* def) -> uint8_t {
        std::string v = c.get_string(key, def);
        if (v == "a" || v == "trigger") return wire::kThumbTap;
        if (v == "up") return wire::kSwipeUp;
        if (v == "down") return wire::kSwipeDown;
        if (v == "left") return wire::kSwipeLeft;
        if (v == "right") return wire::kSwipeRight;
        return 0;
    };
    // Defaults from Minty's recording: her thumb "up" reads as swipe back, "left" as swipe to the knuckle.
    // swipe_inverted flips both axes (like inverted scrolling on a mouse).
    gesture_bit_[1] = bit("swipe_to_tip", "right");
    gesture_bit_[2] = bit("swipe_to_knuckle", "left");
    gesture_bit_[3] = bit("swipe_forward", "down");
    gesture_bit_[4] = bit("swipe_back", "up");
    if (c.get_bool("swipe_inverted", false))
        for (int g = 1; g <= 4; ++g) {
            uint8_t& b = gesture_bit_[g];
            b = b == wire::kSwipeUp ? wire::kSwipeDown : b == wire::kSwipeDown ? wire::kSwipeUp
              : b == wire::kSwipeLeft ? wire::kSwipeRight : b == wire::kSwipeRight ? wire::kSwipeLeft : static_cast<wire::Gestures>(b);
        }
    gesture_bit_[5] = bit("thumb_tap", "trigger");
    tap_is_trigger_ = c.get_string("thumb_tap", "trigger") == "trigger";
    tap_after_pinch_ms_ = c.get_int("thumb_tap_after_pinch_ms", tap_after_pinch_ms_);
    tap_after_swipe_ms_ = c.get_int("thumb_tap_after_swipe_ms", tap_after_swipe_ms_);
    dashboard_gap_ms_ = c.get_int("dashboard_gap_ms", dashboard_gap_ms_);
    point_index_on_ = static_cast<float>(c.get_double("point_index_straightness", point_index_on_));
    point_curl_on_ = static_cast<float>(c.get_double("point_others_curled", point_curl_on_));
    value_follows_click_ = c.get_bool("pinch_value_follows_click", value_follows_click_);
    value_max_unclicked_ = static_cast<float>(c.get_double("pinch_value_max_unclicked", value_max_unclicked_));
}

HandFrame HandProcessor::process(const HandState& in, const Pose& head) {
    notes.clear();
    HandFrame f;
    f.hand = in;
    f.hand.side = side_;
    static constexpr Joint kTips[4] = {Joint::IndexTip, Joint::MiddleTip, Joint::RingTip, Joint::LittleTip};
    if (!in.tracked) {
        index_.update(f.hand);
        for (int i = 0; i < 4; ++i) meta_[i].update(f.hand, kTips[i]);
        aim_.reset();
        pin_.reset();
        prev_buttons_ = prev_gestures_ = 0;
        // A palm turned towards you is often hidden for a moment as unsure (UmeTrack's own model especially); keep
        // the dashboard gesture through short gaps so the hold doesn't start over with a now-closed hand.
        if (in.timestamp_ns - last_tracked_ns_ > int64_t(dashboard_gap_ms_) * 1000000) dashboard_.reset();
        system_until_ = 0;
        for (auto& u : gesture_until_) u = 0;
        pointing_ = false;
        tap_click_until_ = 0;
        hybrid_on_[0] = hybrid_on_[1] = false;
        ml_start_until_[0] = ml_start_until_[1] = 0;
        return f;
    }

    last_tracked_ns_ = in.timestamp_ns;
    PinchResult pinch;
    PinchResult rule_pinch;  // before hybrid gating: the dashboard gesture uses this
    bool other_click[4] = {};
    if (meta_pinch_) {
        PinchResult m[4];
        for (int i = 0; i < 4; ++i) {
            m[i] = meta_[i].update(f.hand, kTips[i]);
            f.pinch[i] = m[i].strength;
            other_click[i] = m[i].click;
        }
        rule_pinch = m[0];
        // Hybrid needs the microgesture model's PinchStart (Meta's models only). Without it (UmeTrack's own model,
        // MediaPipe) pinches never started (Minty: stuck at ~10%), so it works as pinch_mode = meta there.
        if (hybrid_pinch_ && in.gesture_model) {
            // Meta's hybrid mode: an index (middle) pinch only starts once the microgesture model also says
            // PinchStart (MiddlePinchStart), so a thumb swipe along the finger doesn't click; it ends by the rule.
            const int start_gesture[2] = {6, 9};
            for (int i = 0; i < 2; ++i) {
                if (in.gesture == start_gesture[i]) ml_start_until_[i] = in.timestamp_ns + int64_t(hybrid_window_ms_) * 1000000;
                bool was = hybrid_on_[i];
                if (!m[i].click) {
                    hybrid_on_[i] = false;
                } else if (!was && in.timestamp_ns < ml_start_until_[i]) {
                    hybrid_on_[i] = true;
                    ml_start_until_[i] = 0;
                }
                m[i].pressed = !was && hybrid_on_[i];
                m[i].released = was && !hybrid_on_[i];
                m[i].click = hybrid_on_[i];
                other_click[i] = m[i].click;
            }
        }
        pinch = m[0];
    } else {
        pinch = index_.update(f.hand);
        rule_pinch = pinch;
        f.pinch[0] = pinch.strength;
        for (int i = 1; i < 4; ++i) {
            f.pinch[i] = PinchDetector::strength(f.hand, kTips[i], pinch_s_);
            other_click[i] = f.pinch[i] >= other_on_;
        }
    }
    f.grip = 1.0f - DashboardGesture::openness(f.hand);
    f.aim = aim_.update(f.hand, head);

    // With the palm towards you Meta's gesture model rarely says "pinch start" (hybrid would block it), and a swipe
    // can't click anything while the gesture is armed anyway: the dashboard uses the pinch rule directly.
    if (dashboard_.update(f.hand, head, rule_pinch)) {
        if (dashboard_blocked_) {
            notes.push_back("dashboard gesture skipped: both hands pinching (passthrough)");
        } else {
            system_until_ = in.timestamp_ns + static_cast<int64_t>(system_pulse_ms_) * 1000000;
            notes.push_back("dashboard gesture fired");
        }
    }
    // The open-palm pinch for the passthrough gesture, with the dashboard gesture's angle (10 degrees more once
    // pinching, so a wobble doesn't cancel it) and openness (only to start: the hand closes a little as it pinches).
    {
        float angle = dash_s_.palm_angle_deg + (palm_pinch_ ? 10.0f : 0.0f);
        palm_pinch_ = f.hand.tracked && rule_pinch.click && DashboardGesture::palm_faces(f.hand, head, angle) &&
                      (palm_pinch_ || DashboardGesture::openness(f.hand) >= dash_s_.min_openness);
    }

    uint8_t b = 0;
    if (dashboard_.armed()) {
        // Palm towards you: this pinch belongs to the dashboard gesture, not to whatever the laser points at.
        b |= wire::kDashboardArmed;
    } else if (pinch.click) {
        b |= wire::kIndexPinch;
    }
    if (other_click[1]) b |= wire::kMiddlePinch;
    if (other_click[2]) b |= wire::kRingPinch;
    if (other_click[3]) b |= wire::kPinkyPinch;
    if (f.grip >= grip_on_) b |= wire::kGrip;
    if (in.timestamp_ns < system_until_) b |= wire::kSystem;
    f.buttons = b;
    const bool rule_click = (b & wire::kIndexPinch) != 0;
    // Taps right after a swipe (the thumb coming back) don't count. (Weak taps at a swipe's start are dropped
    // earlier, by the microgesture margin rule.)
    int gesture = in.gesture;
    if ((gesture >= 1 && gesture <= 4) || gesture == 11) last_swipe_ns_ = in.timestamp_ns;
    if (gesture == 5 && in.timestamp_ns - last_swipe_ns_ <= int64_t(tap_after_swipe_ms_) * 1000000) gesture = 0;
    if (gesture > 0 && gesture < 10 && gesture_bit_[gesture]) {
        uint8_t g = gesture_bit_[gesture];
        if (side_ == Side::Left && (g & (wire::kSwipeLeft | wire::kSwipeRight)))
            g = g == wire::kSwipeLeft ? wire::kSwipeRight : wire::kSwipeLeft;
        // One direction at a time: a new swipe replaces any still-held one.
        if (g != wire::kThumbTap) {
            for (int i = 1; i < 5; ++i) gesture_until_[i] = 0;
            last_swipe_bit_ = g;
        }
        for (int i = 0; i < 8; ++i)
            if (g == (1 << i))
                gesture_until_[i] =
                    in.timestamp_ns + int64_t(g == wire::kThumbTap ? gesture_hold_ms_ : swipe_hold_ms_) * 1000000;
        ++stats.gestures;
    }
    if (in.gesture == 11) {
        // Held swipe: push the stick the last swipe's way until let go. The hold is only known ~0.6 s after the
        // swipe, often after its own swipe_hold_ms ran out, so it can't just extend that one.
        for (int i = 1; i < 5; ++i)
            if (last_swipe_bit_ == (1 << i)) gesture_until_[i] = INT64_MAX;
    } else if (in.gesture == 12) {
        for (int i = 1; i < 5; ++i) gesture_until_[i] = 0;
    }
    for (int i = 0; i < 8; ++i)
        if (in.timestamp_ns < gesture_until_[i]) f.gestures |= static_cast<uint8_t>(1 << i);
    // Thumb tap as the trigger too (menus: point, tap to click, swipe to scroll), unless the index pinch is
    // taken by the dashboard gesture.
    // The model reports a tap after it's over, often right after the pinch rule already clicked for the same thumb
    // movement: a second click there would undo the first (toggles, checkboxes). So a tap only clicks when the index
    // pinch hasn't clicked within thumb_tap_after_pinch_ms.
    if (f.buttons & wire::kIndexPinch) last_pinch_ns_ = in.timestamp_ns;
    if (tap_is_trigger_ && gesture == 5 && !dashboard_.armed() &&
        in.timestamp_ns - last_pinch_ns_ > int64_t(tap_after_pinch_ms_) * 1000000)
        tap_click_until_ = in.timestamp_ns + int64_t(gesture_hold_ms_) * 1000000;
    if (in.timestamp_ns < tap_click_until_) {
        f.buttons |= wire::kIndexPinch;
        f.pinch[0] = 1.0f;
    }
    // Click pinning: hold the laser where it was aimed while a click happens. Pinned in the room when the head pose
    // is known, so turning your head during a click doesn't drag the pinned laser along.
    {
        bool click = (f.buttons & wire::kIndexPinch) != 0 && !dashboard_.armed();
        Pose to_room = room_valid_ ? room_head_ * inverse(head) : Pose{};
        Pose out = pin_.update(to_room * f.aim, click, in.timestamp_ns);
        f.aim = inverse(to_room) * out;
    }
    // Pointing (as Steam Link's index_point): index straight, middle/ring/little curled, not pinching.
    {
        auto straight = [&](Joint prox, Joint tip) {
            Joint inter = static_cast<Joint>(static_cast<int>(prox) + 1), dist = static_cast<Joint>(static_cast<int>(prox) + 2);
            float bones = distance(f.hand.pos(prox), f.hand.pos(inter)) + distance(f.hand.pos(inter), f.hand.pos(dist)) +
                          distance(f.hand.pos(dist), f.hand.pos(tip));
            return bones > 1e-5f ? distance(f.hand.pos(prox), f.hand.pos(tip)) / bones : 0.0f;
        };
        float idx = straight(Joint::IndexProximal, Joint::IndexTip);
        bool pinching = (f.buttons & wire::kIndexPinch) != 0;
        if (!pointing_)
            pointing_ = !pinching && idx >= point_index_on_ && f.grip >= point_curl_on_;
        else
            pointing_ = !pinching && idx >= point_index_on_ - 0.05f && f.grip >= point_curl_on_ - 0.1f;
        if (pointing_) f.gestures |= wire::kIndexPoint;
    }
    {
        // What started or stopped this frame, for the log (which input clicked what).
        uint8_t up = f.buttons & ~prev_buttons_, gup = f.gestures & ~prev_gestures_, gdown = prev_gestures_ & ~f.gestures;
        if (up & wire::kIndexPinch) notes.push_back(rule_click ? "click (pinch rule)" : "click (thumb tap)");
        if (up & wire::kDashboardArmed) notes.push_back("dashboard gesture armed (palm towards you)");
        if ((prev_buttons_ & wire::kDashboardArmed) && !(f.buttons & wire::kDashboardArmed))
            notes.push_back("dashboard gesture disarmed");
        if (up & wire::kMiddlePinch) notes.push_back("middle pinch");
        if (up & wire::kRingPinch) notes.push_back("ring pinch");
        if (up & wire::kPinkyPinch) notes.push_back("little pinch (right click in the dashboard)");
        if (gup & wire::kIndexPoint) notes.push_back("pointing on (thumbstick pressed)");
        if (gdown & wire::kIndexPoint) notes.push_back("pointing off");
        prev_buttons_ = f.buttons;
        prev_gestures_ = f.gestures;
    }
    ++stats.frames;
    stats.armed_frames += dashboard_.armed();
    if (pinch.pressed && !dashboard_.armed()) ++stats.clicks;
    if (value_follows_click_) {
        // 1 while clicked, else the strength squeezed under pinch_value_max_unclicked (still a hint of "about to
        // pinch" for games that show it).
        float cap = value_max_unclicked_;
        auto shape = [cap](float strength, bool click) { return click ? 1.0f : cap * strength; };
        // Full value only when a click is actually sent (not while the dashboard gesture holds the pinch).
        // f.buttons, not b: a thumb tap's trigger click gets the full value too (it read ~10% before).
        f.pinch[0] = shape(f.pinch[0], (f.buttons & wire::kIndexPinch) != 0);
        for (int i = 1; i < 4; ++i) f.pinch[i] = shape(f.pinch[i], other_click[i]);
    }
    return f;
}

}  // namespace fht
