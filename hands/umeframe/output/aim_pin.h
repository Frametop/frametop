// Click pinning for the laser, after the idea in Meta's Interaction SDK ("recoil assist", "soft pinning"; names only,
// values ours): closing a pinch or tapping the thumb moves the hand a little, which nudged the laser off what you
// aimed at. When a click starts, the laser goes back to where it pointed `rewind_ms` before and stays there until the
// hand clearly moves (a drag) or `after_release_ms` after the click ends, then eases back to the live aim.
#pragma once
#include <cmath>
#include <cstdint>
#include <deque>
#include <utility>

#include "common/config.h"
#include "fht/math.h"

namespace fht {

struct AimPinSettings {
    bool on = true;
    int rewind_ms = 80;          // pin where the laser was this long before the click registered
    float release_deg = 1.5f;    // the live aim turned this far from the pin: a drag, let go (Minty's tuning)
    float release_m = 0.03f;     // ... or the ray origin moved this far
    int after_release_ms = 150;  // stay pinned this long after the click ends (opening the fingers moves the hand too)
    int resync_ms = 150;         // then ease back to the live aim over this long
    static AimPinSettings from(const Config& c) {
        AimPinSettings s;
        s.on = c.get_bool("aim_pin", s.on);
        s.rewind_ms = c.get_int("aim_pin_rewind_ms", s.rewind_ms);
        s.release_deg = static_cast<float>(c.get_double("aim_pin_release_deg", s.release_deg));
        s.release_m = static_cast<float>(c.get_double("aim_pin_release_cm", s.release_m * 100)) / 100.0f;
        s.after_release_ms = c.get_int("aim_pin_after_release_ms", s.after_release_ms);
        s.resync_ms = c.get_int("aim_pin_resync_ms", s.resync_ms);
        return s;
    }
};

class AimPin {
public:
    void set_settings(const AimPinSettings& s) { s_ = s; }
    void reset() {
        hist_.clear();
        pinned_ = resyncing_ = was_click_ = false;
        release_ts_ = 0;
    }
    bool pinned() const { return pinned_; }

    // aim in a space that doesn't move with the head if possible (the room); click = the trigger is held.
    Pose update(const Pose& aim, bool click, int64_t ts) {
        const int64_t ms = 1000000;
        hist_.push_back({ts, aim});
        while (hist_.size() > 1 && ts - hist_.front().first > 300 * ms) hist_.pop_front();
        Pose out = aim;
        if (s_.on && click && !was_click_) {
            pin_ = hist_.front().second;
            for (const auto& h : hist_)
                if (h.first <= ts - s_.rewind_ms * ms) pin_ = h.second;
            pinned_ = true;
            resyncing_ = false;
            release_ts_ = 0;
        }
        if (pinned_) {
            if (!click && was_click_) release_ts_ = ts;
            float c = dot(rotate(pin_.orientation, {0, 0, -1}), rotate(aim.orientation, {0, 0, -1}));
            float deg = std::acos(std::fmax(-1.0f, std::fmin(1.0f, c))) * 57.29578f;
            bool moved = deg > s_.release_deg || distance(pin_.position, aim.position) > s_.release_m;
            bool done = !click && release_ts_ && ts - release_ts_ >= s_.after_release_ms * ms;
            if (moved || done || !s_.on) {
                pinned_ = false;
                resyncing_ = s_.resync_ms > 0;
                resync_from_ = pin_;
                resync_ts_ = ts;
            } else {
                out = pin_;
            }
        }
        if (!pinned_ && resyncing_) {
            float k = static_cast<float>(ts - resync_ts_) / (s_.resync_ms * ms);
            if (k >= 1) {
                resyncing_ = false;
            } else {
                k = k * k * (3 - 2 * k);
                out.position = lerp(resync_from_.position, aim.position, k);
                Quat a = resync_from_.orientation, b = aim.orientation;
                if (a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z < 0) b = {-b.w, -b.x, -b.y, -b.z};
                Quat q{a.w + (b.w - a.w) * k, a.x + (b.x - a.x) * k, a.y + (b.y - a.y) * k, a.z + (b.z - a.z) * k};
                float n = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
                out.orientation = n > 1e-6f ? Quat{q.w / n, q.x / n, q.y / n, q.z / n} : b;
            }
        }
        was_click_ = click;
        return out;
    }

private:
    AimPinSettings s_;
    std::deque<std::pair<int64_t, Pose>> hist_;
    bool pinned_ = false, resyncing_ = false, was_click_ = false;
    Pose pin_{}, resync_from_{};
    int64_t release_ts_ = 0, resync_ts_ = 0;
};

}  // namespace fht
