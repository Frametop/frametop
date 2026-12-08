#include "gestures/gestures.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace fht {

// ================================================================ Pinch

PinchSettings PinchSettings::from(const Config& c) {
    PinchSettings s;
    s.closed_m = static_cast<float>(c.get_double("pinch_closed_m", s.closed_m));
    s.open_m = static_cast<float>(c.get_double("pinch_open_m", s.open_m));
    s.on = static_cast<float>(c.get_double("pinch_on", s.on));
    s.off = static_cast<float>(c.get_double("pinch_off", s.off));
    s.debounce_ms = c.get_int("pinch_debounce_ms", s.debounce_ms);
    s.click_mm = static_cast<float>(c.get_double("pinch_click_distance_mm", s.click_mm));
    s.release_mm = static_cast<float>(c.get_double("pinch_release_distance_mm", s.release_mm));
    if (s.click_mm > 0 && s.release_mm < s.click_mm) s.release_mm = s.click_mm + 10;
    s.smooth_min_cutoff_hz = static_cast<float>(c.get_double("pinch_smooth_min_cutoff_hz", 6.0));
    s.smooth_beta = static_cast<float>(c.get_double("pinch_smooth_beta", s.smooth_beta));
    if (s.open_m <= s.closed_m) s.open_m = s.closed_m + 0.001f;
    if (s.off > s.on) s.off = s.on;
    return s;
}

float PinchDetector::strength(const HandState& hand, const PinchSettings& s) {
    return strength(hand, Joint::IndexTip, s);
}

float PinchDetector::strength(const HandState& hand, Joint finger_tip, const PinchSettings& s) {
    float d = distance(hand.pos(Joint::ThumbTip), hand.pos(finger_tip));
    // Tip positions are joint centers; subtract the tip radii so touching tips read as 0.
    d -= hand.joints[static_cast<int>(Joint::ThumbTip)].radius + hand.joints[static_cast<int>(finger_tip)].radius;
    if (d < 0) d = 0;
    return clamp01((s.open_m - d) / (s.open_m - s.closed_m));
}

MetaPinchSettings MetaPinchSettings::from(const Config& c) {
    MetaPinchSettings s;
    s.range_mm = static_cast<float>(c.get_double("pinch_meta_range_mm", s.range_mm));
    s.start = static_cast<float>(c.get_double("pinch_meta_start", s.start));
    s.keep = static_cast<float>(c.get_double("pinch_meta_smoothing", s.keep));
    return s;
}

float MetaPinch::bone_distance(const HandState& hand, Joint finger_tip) {
    Vec3 ta = hand.pos(Joint::ThumbDistal), tb = hand.pos(Joint::ThumbTip);
    Joint distal = static_cast<Joint>(static_cast<int>(finger_tip) - 1);
    Vec3 fa = hand.pos(distal), fb = hand.pos(finger_tip);
    float best = 1e9f;
    for (int i = 0; i <= 4; ++i)
        for (int j = 0; j <= 4; ++j)
            best = std::min(best, distance(ta + (tb - ta) * (i * 0.25f), fa + (fb - fa) * (j * 0.25f)));
    return best;
}

PinchResult MetaPinch::update(const HandState& hand, Joint finger_tip) {
    PinchResult r;
    if (!hand.tracked) {  // Meta: a pinch always ends when the hand is lost
        r.released = click_;
        reset();
        return r;
    }
    float x = clamp01(bone_distance(hand, finger_tip) * 1000.0f / s_.range_mm);
    float s = 1.0f - x * x * (3.0f - 2.0f * x);  // 1 - smoothstep
    float prev = f_;
    f_ = s_.keep * s + (1.0f - s_.keep) * prev;
    if (!click_) {
        if (f_ > s_.start || (f_ > 0.01f && f_ > 10.0f * prev)) click_ = r.pressed = true;
    } else if (f_ < prev / 9.0f) {
        click_ = false;
        r.released = true;
    }
    r.strength = f_;
    r.click = click_;
    return r;
}

PinchResult PinchDetector::update(const HandState& hand) {
    PinchResult r;
    if (!hand.tracked) {
        r.released = click_;
        reset();
        return r;
    }
    // Thumb-index center distance, smoothed.
    float dist = distance(hand.pos(Joint::ThumbTip), hand.pos(Joint::IndexTip));
    if (s_.smooth_min_cutoff_hz > 0) {
        filter_.set_params({s_.smooth_min_cutoff_hz, s_.smooth_beta, 1.0f});
        dist = filter_.filter(dist, hand.timestamp_ns);
    }
    float gap = dist - hand.joints[static_cast<int>(Joint::ThumbTip)].radius - hand.joints[static_cast<int>(Joint::IndexTip)].radius;
    r.strength = clamp01((s_.open_m - std::max(gap, 0.0f)) / (s_.open_m - s_.closed_m));
    bool want = click_ ? (r.strength >= s_.off) : (r.strength >= s_.on);
    if (s_.click_mm > 0) {
        float mm = dist * 1000.0f;
        want = click_ ? mm <= s_.release_mm : mm <= s_.click_mm;
    }
    if (want != click_) {
        if (!pending_) {
            pending_ = true;
            pending_since_ = hand.timestamp_ns;
        }
        if (hand.timestamp_ns - pending_since_ >= static_cast<int64_t>(s_.debounce_ms) * 1000000) {
            click_ = want;
            pending_ = false;
            (want ? r.pressed : r.released) = true;
        }
    } else {
        pending_ = false;
    }
    r.click = click_;
    return r;
}

// ================================================================ Aim ray

AimSettings AimSettings::from(const Config& c) {
    AimSettings s;
    s.shoulder_offset.x = static_cast<float>(c.get_double("shoulder_offset_x", s.shoulder_offset.x));
    s.shoulder_offset.y = static_cast<float>(c.get_double("shoulder_offset_y", s.shoulder_offset.y));
    s.shoulder_offset.z = static_cast<float>(c.get_double("shoulder_offset_z", s.shoulder_offset.z));
    s.hand_blend = clamp01(static_cast<float>(c.get_double("aim_hand_blend", s.hand_blend)));
    s.body_follow_deg = static_cast<float>(c.get_double("aim_body_follow_deg", s.body_follow_deg));
    s.body_follow_s = static_cast<float>(c.get_double("aim_body_follow_s", s.body_follow_s));
    s.neck_down = static_cast<float>(c.get_double("aim_neck_down", s.neck_down));
    s.neck_back = static_cast<float>(c.get_double("aim_neck_back", s.neck_back));
    // No laser smoothing here: the SteamVR drivers smooth it in room space (head turns don't drag it).
    s.filter.min_cutoff_hz = 1000.0f, s.filter.beta = 0;
    return s;
}

AimRay::AimRay(AimSettings s) : s_(s), origin_f_(s.filter), dir_f_(s.filter) {}

void AimRay::set_settings(AimSettings s) {
    s_ = s;
    origin_f_.set_params(s.filter);
    dir_f_.set_params(s.filter);
}

void AimRay::reset() {
    origin_f_.reset();
    dir_f_.reset();
    body_ok_ = false;
}

// Shoulder in head space from the room head pose: world up for the height, the body's yaw for left/right/back.
Vec3 AimRay::room_shoulder(Side side, int64_t ts) {
    Quat inv = conjugate(room_head_.orientation);
    Vec3 up = rotate(inv, {0, 1, 0});
    Vec3 hf = rotate(room_head_.orientation, {0, 0, -1});
    hf.y = 0;
    hf = normalize(hf, body_fwd_);
    if (!body_ok_ || s_.body_follow_deg <= 0) {
        body_fwd_ = hf;
        body_ok_ = true;
    } else {
        float dt = body_ts_ && ts > body_ts_ ? std::min(static_cast<float>(ts - body_ts_) * 1e-9f, 0.2f) : 0.0f;
        // Signed yaw from the body to the head, around world up.
        float a = std::atan2(cross(body_fwd_, hf).y, dot(body_fwd_, hf));
        float dz = s_.body_follow_deg * 3.14159265f / 180.0f;
        float turn = 0;
        if (a > dz) turn = a - dz;
        else if (a < -dz) turn = a + dz;
        float rest = a - turn;
        if (s_.body_follow_s > 0) turn += rest * (1.0f - std::exp(-dt / s_.body_follow_s));
        float c = std::cos(turn), sn = std::sin(turn);
        // rotate body_fwd_ about +Y by `turn` (same sense as the atan2 above)
        Vec3 b = body_fwd_;
        Vec3 r{b.x * c + b.z * sn, 0, -b.x * sn + b.z * c};
        body_fwd_ = normalize(r, hf);
    }
    body_ts_ = ts;
    Vec3 fwd = rotate(inv, body_fwd_);
    Vec3 right = normalize(cross(fwd, up), {1, 0, 0});
    Vec3 off = s_.shoulder_offset;
    if (side == Side::Left) off.x = -off.x;
    // The shoulders hang off the neck, which the head turns about, not off the head's center (between the eyes): a
    // head turn swings the head's center ~10 cm around the neck, and that dragged the laser along with it. The neck
    // point moves with the head (it's part of it); the shoulder offset from it follows the body. Level and facing
    // forward this gives the same shoulder as shoulder_offset.
    Vec3 nk{0, -s_.neck_down, s_.neck_back};  // head space
    return nk + right * off.x + up * (off.y - nk.y) + fwd * (-(off.z - nk.z));
}

Vec3 AimRay::shoulder_position(Side side, const Pose& head, const AimSettings& s) {
    Vec3 off = s.shoulder_offset;
    if (side == Side::Left) off.x = -off.x;
    // Use only the head's yaw so looking up or down doesn't swing the shoulders.
    Vec3 fwd = rotate(head.orientation, {0, 0, -1});
    fwd.y = 0;
    fwd = normalize(fwd);
    Vec3 right = cross(fwd, {0, 1, 0});
    return head.position + right * off.x + Vec3{0, off.y, 0} + fwd * (-off.z);
}

Pose AimRay::update(const HandState& hand, const Pose& head) {
    if (!hand.tracked) {
        reset();
        return {};
    }
    // Origin between the thumb and index knuckles: it barely moves when you pinch.
    Vec3 origin = (hand.pos(Joint::IndexProximal) + hand.pos(Joint::ThumbProximal)) * 0.5f;
    Vec3 shoulder = room_valid_ ? head.position + rotate(head.orientation, room_shoulder(hand.side, hand.timestamp_ns))
                                : shoulder_position(hand.side, head, s_);
    Vec3 from_shoulder = normalize(origin - shoulder);
    Vec3 along_hand = normalize(hand.pos(Joint::IndexProximal) - hand.pos(Joint::Wrist));
    Vec3 dir = normalize(lerp(from_shoulder, along_hand, s_.hand_blend));

    origin = origin_f_.filter(origin, hand.timestamp_ns);
    dir = normalize(dir_f_.filter(dir, hand.timestamp_ns));
    return {origin, look_rotation(dir, {0, 1, 0})};
}

// ================================================================ Dashboard

TwoHandPinchSettings TwoHandPinchSettings::from(const Config& c) {
    TwoHandPinchSettings s;
    s.enabled = c.get_bool("passthrough_pinch", s.enabled);
    s.start_window_ms = c.get_int("passthrough_pinch_window_ms", s.start_window_ms);
    s.hold_ms = c.get_int("passthrough_pinch_hold_ms", s.hold_ms);
    s.max_move_m = static_cast<float>(c.get_double("passthrough_pinch_max_move_cm", s.max_move_m * 100) / 100);
    return s;
}

bool TwoHandPinch::update(int64_t t, bool lp, const Vec3& lw, bool rp, const Vec3& rw) {
    const bool p[2] = {lp, rp};
    const Vec3 w[2] = {lw, rw};
    for (int k = 0; k < 2; ++k) {
        if (p[k] && !was_[k]) start_[k] = t;
        was_[k] = p[k];
    }
    if (!p[0] || !p[1]) {  // a hand let go (or was lost): ready for the next one
        holding_ = spent_ = engaged_ = false;
        return false;
    }
    if (!s_.enabled || spent_) return false;
    if (!holding_) {
        int64_t apart = start_[0] > start_[1] ? start_[0] - start_[1] : start_[1] - start_[0];
        if (apart > int64_t(s_.start_window_ms) * 1000000) {  // one hand after the other: a hold, not this gesture
            spent_ = true;
            return false;
        }
        holding_ = engaged_ = true;
        hold_from_ = std::max(start_[0], start_[1]);
        at_[0] = w[0];
        at_[1] = w[1];
    }
    for (int k = 0; k < 2; ++k)
        if (length(w[k] - at_[k]) > s_.max_move_m) {  // moving: something else (a grab and pull)
            holding_ = false;
            spent_ = true;
            return false;
        }
    if (t - hold_from_ >= int64_t(s_.hold_ms) * 1000000) {
        holding_ = false;
        spent_ = true;
        return true;
    }
    return false;
}

DashboardSettings DashboardSettings::from(const Config& c) {
    DashboardSettings s;
    s.enabled = c.get_bool("dashboard_gesture", s.enabled);
    // Either hand by default (2026-11-26: left-only tripped people up); "both" means the same.
    std::string h = c.get_string("dashboard_hand", "either");
    s.hand = h == "right" ? 1 : (h == "left" ? 0 : 2);
    s.palm_angle_deg = static_cast<float>(c.get_double("dashboard_palm_angle_deg", s.palm_angle_deg));
    s.min_openness = static_cast<float>(c.get_double("dashboard_min_openness", s.min_openness));
    s.hold_ms = c.get_int("dashboard_hold_ms", s.hold_ms);
    return s;
}

float DashboardGesture::openness(const HandState& h) {
    // Straightness of a finger: chord length / summed bone lengths (1 = straight, about 0.4 = fully curled).
    auto straight = [&](Joint prox, Joint inter, Joint dist, Joint tip) {
        float bones = distance(h.pos(prox), h.pos(inter)) + distance(h.pos(inter), h.pos(dist)) +
                      distance(h.pos(dist), h.pos(tip));
        return bones > 1e-5f ? distance(h.pos(prox), h.pos(tip)) / bones : 0.0f;
    };
    float s = (straight(Joint::MiddleProximal, Joint::MiddleIntermediate, Joint::MiddleDistal, Joint::MiddleTip) +
               straight(Joint::RingProximal, Joint::RingIntermediate, Joint::RingDistal, Joint::RingTip) +
               straight(Joint::LittleProximal, Joint::LittleIntermediate, Joint::LittleDistal, Joint::LittleTip)) /
              3.0f;
    return clamp01((s - 0.5f) / 0.45f);  // 0.5 -> 0, 0.95+ -> 1
}

bool DashboardGesture::palm_faces(const HandState& h, const Pose& head, float max_angle_deg) {
    // +Y of the palm joint points out of the back of the hand, so the palm faces -Y.
    Vec3 palm_normal = -rotate(h.rot(Joint::Palm), {0, 1, 0});
    Vec3 to_eyes = normalize(head.position - h.pos(Joint::Palm));
    return dot(palm_normal, to_eyes) >= std::cos(max_angle_deg * 3.14159265f / 180.0f);
}

bool DashboardGesture::applies_to(Side side) const {
    return s_.hand == 2 || s_.hand == static_cast<int>(side);
}

bool DashboardGesture::update(const HandState& hand, const Pose& head, const PinchResult& pinch) {
    if (!s_.enabled || !hand.tracked || !applies_to(hand.side)) {
        reset();
        return false;
    }
    // While holding the pinch, allow 10 degrees more so a small wobble doesn't cancel it.
    float angle = s_.palm_angle_deg + (holding_ ? 10.0f : 0.0f);
    bool facing = palm_faces(hand, head, angle);
    // Openness only gates arming; once you start pinching, the hand naturally closes a little.
    armed_ = facing && (holding_ || openness(hand) >= s_.min_openness);
    if (!armed_) {
        holding_ = false;
        fired_ = false;
        return false;
    }
    if (!pinch.click) {
        holding_ = false;
        fired_ = false;
        return false;
    }
    if (!holding_) {
        if (!pinch.pressed) return false;  // the pinch must start while armed
        holding_ = true;
        hold_start_ = hand.timestamp_ns;
    }
    if (!fired_ && hand.timestamp_ns - hold_start_ >= static_cast<int64_t>(s_.hold_ms) * 1000000) {
        fired_ = true;
        return true;
    }
    return false;
}

}  // namespace fht
