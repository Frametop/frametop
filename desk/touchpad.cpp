#include "touchpad.h"

#include <algorithm>
#include <cmath>

namespace desk {

namespace {
constexpr float kOn = 0.6f, kOff = 0.4f;            // a digit touches above the one, lets go below the other
constexpr float kTapMm = 3;
constexpr int64_t kMs = 1'000'000;
constexpr int64_t kTapNs = 250 * kMs, kDragNs = 250 * kMs;   // after a tap the button stays down this long: touch again to drag
constexpr int64_t kTogetherNs = 80 * kMs;           // fingers landing within this land together: a tap with two
constexpr int64_t kLiftNs = 200 * kMs;              // how far back coming off the pad can have moved the pointer
constexpr float kRestMmS = 6;                       // slower than this, a finger rests
constexpr float kSmoothS = 0.030f, kPointerGlideS = 0.3f, kScrollGlideS = 0.5f;

// Slow motion counts for less, so a resting finger's tremor doesn't show: half at 12 mm/s, nearly all of it at 48.
float steady(float speed) { return speed * speed / (speed * speed + 12.0f * 12.0f); }
}  // namespace

void Touchpad::button(bool down) {
    if (down == down_) return;
    down_ = down;
    out_.left += down ? 'd' : 'u';
}

void Touchpad::end() {
    button(false);
    touching_ = {}, one_since_ = 0, g_ = G::Idle, last_ = 0;
}

Vec3 Touchpad::smooth(Vec3 m, float dt) {
    if (dt <= 0) return {};
    const Vec3 v = m * (1 / dt);
    recent_ = {v, recent_[0], recent_[1]};
    // Averaged, but the faster the less, and a resting finger ends it: else the pointer creeps on after a stop.
    const float speed = length(v), tau = kSmoothS / (1 + std::max(speed, length(smooth_v_)) / 15);
    smooth_v_ = speed < kRestMmS ? v : smooth_v_ + (v - smooth_v_) * (1 - std::exp(-dt / tau));
    return smooth_v_ * (dt * steady(length(smooth_v_)));
}

float Touchpad::steps(Vec3 m, float speed) const {
    return m.y / std::max(s_.scroll_mm, 0.5f) * std::clamp(speed / 120, 1.0f, 2.5f);
}

// A fingertip slides away from you as it comes off the pad, which moved the pointer off small icons. So it goes back to
// where the finger last rested, or, if it never did but was slow, by the last frame. Fast motion is meant.
Vec3 Touchpad::undo_lift(int64_t ns) const {
    Vec3 since, last, back;
    bool rested = false;
    for (size_t i = steps_.size(); i-- > 0 && ns - steps_[i].ns <= kLiftNs && steps_[i].speed < 40;) {
        if (steps_[i].speed < 10) back = since, rested = true;
        since = since + steps_[i].sent;
        if (ns - steps_[i].ns <= 45 * kMs && steps_[i].speed < 25) last = since;
    }
    return rested ? back : last;
}

void Touchpad::flick(bool scroll, int64_t since) {
    // All of the last three frames count, so a finger that stopped before lifting doesn't glide; the fastest gives the
    // speed, since the last ones slow down as the finger comes off.
    float mean = 0, top = 0;
    Vec3 v;
    for (const Vec3 &r : recent_) {
        const float speed = scroll ? std::fabs(r.y) : length(r);
        mean += speed / 3;
        if (speed > top) top = speed, v = r;
    }
    if (mean < (scroll ? 40.0f : 80.0f)) return;
    glide_ = scroll ? Glide::Scroll : Glide::Pointer;
    glide_v_ = v * std::min(1.0f, 500 / top);
    glide_ns_ = since;
}

void Touchpad::step(int64_t ns, const TouchReader::Touch &t) {
    for (size_t d = 0; d < touching_.size(); ++d) touching_[d] = t.chance[d] > (touching_[d] ? kOff : kOn);
    const bool one = touching_[1] || touching_[2], two = touching_[1] && touching_[2];
    const int64_t before = last_ ? last_ : ns;
    const float dt = std::clamp(static_cast<float>(ns - before) * 1e-9f, 0.0f, 0.1f);
    last_ = ns;
    switch (g_) {
        case G::Idle:
            if (down_ && (two || ns >= up_at_)) button(false);   // not dragging: the click ends
            if (!one) break;
            g_ = two ? G::Two : G::One;
            finger_ = touching_[1] ? 1 : 2;
            start_ = ns, tap_ = true, moving_ = false, one_since_ = 0;
            travel_ = 0, held_ = net_ = sent_ = smooth_v_ = {}, recent_ = {}, steps_.clear();
            stopper_ = gliding(), glide_ = Glide::None;
            frames_two_ = two, frames_three_ = two && touching_[3];
            break;
        case G::One:
            one_finger(ns, before, dt, t);
            break;
        case G::Two:
            two_fingers(ns, before, dt, t);
            break;
        case G::Lifting:   // after two fingers, wait until both are up, or both down again
            if (two) {
                g_ = G::Two, start_ = ns, tap_ = false, travel_ = 0, one_since_ = 0;
                recent_ = {}, smooth_v_ = {}, glide_ = Glide::None;
            } else if (!one) {
                g_ = G::Idle;
            }
            break;
    }
}

void Touchpad::one_finger(int64_t ns, int64_t before, float dt, const TouchReader::Touch &t) {
    if (touching_[1] && touching_[2]) {   // a second finger joined: scrolling now, or a tap if they came down together
        tap_ = !down_ && !moving_ && ns - start_ <= kTogetherNs;
        button(false);
        g_ = G::Two, frames_two_ = 1, frames_three_ = touching_[3];
        travel_ = 0, one_since_ = 0, recent_ = {}, smooth_v_ = {};
        return;
    }
    const auto f = static_cast<size_t>(finger_);
    if (!touching_[f]) {
        const bool tap = !stopper_ && ns - start_ <= kTapNs && length(net_) <= kTapMm;
        const Vec3 back = tap ? sent_ : undo_lift(ns);
        acc_x_ -= back.x * s_.gain, acc_y_ += back.y * s_.gain;
        if (tap) {
            button(false);   // the second tap of a double click
            button(true);
            up_at_ = ns + kDragNs;
        } else {
            if (moving_ && !down_) flick(false, before);
            button(false);   // a drag ends
        }
        g_ = G::Idle;
        return;
    }
    const Vec3 m = Vec3{t.speed[f][0], t.speed[f][1], 0} * dt;
    travel_ += length(m), net_ = net_ + m;
    Vec3 go = smooth(m, dt);
    while (!steps_.empty() && ns - steps_.front().ns > kLiftNs) steps_.erase(steps_.begin());
    steps_.push_back({ns, length(recent_[0]), {}});
    if (!moving_) {   // hold the motion back until it's clearly not a tap
        if (travel_ <= kTapMm) {
            held_ = held_ + m;
            return;
        }
        moving_ = true;
        go = go + held_ * steady(length(smooth_v_));   // no jump into a slow start
    }
    sent_ = sent_ + go, steps_.back().sent = go;
    acc_x_ += go.x * s_.gain, acc_y_ -= go.y * s_.gain;   // away from you is up the screen
}

void Touchpad::two_fingers(int64_t ns, int64_t before, float dt, const TouchReader::Touch &t) {
    const bool one = touching_[1] || touching_[2], two = touching_[1] && touching_[2];
    if (!two && one) {   // one finger missing: a moment's doubt, or lifting one after the other
        if (!one_since_) one_since_ = ns;
        if (ns - one_since_ < 70 * kMs) return;
    }
    if (!two) {
        const int64_t up = one_since_ ? one_since_ : ns;   // when the first finger left
        if (tap_ && !stopper_ && up - start_ <= kTapNs && travel_ <= kTapMm) {
            // Three fingers if the ring finger was down for half of it: it often brushes the desk in a two-finger tap.
            ++(2 * frames_three_ >= frames_two_ ? out_.middle_clicks : out_.right_clicks);
        }
        if (travel_ > kTapMm) flick(true, one_since_ ? std::min(one_since_, before) : before);
        g_ = one ? G::Lifting : G::Idle;
        return;
    }
    one_since_ = 0, ++frames_two_, frames_three_ += touching_[3];
    const Vec3 m = Vec3{(t.speed[1][0] + t.speed[2][0]) / 2, (t.speed[1][1] + t.speed[2][1]) / 2, 0} * dt;
    travel_ += length(m);
    const Vec3 go = smooth(m, dt);
    if (travel_ > kTapMm) acc_wheel_ += steps(go, std::fabs(smooth_v_.y));
}

Touchpad::Mouse Touchpad::take(int64_t ns) {
    if (g_ == G::Idle && down_ && ns >= up_at_) button(false);
    if (gliding() && ns > glide_ns_) {
        const float dt = std::min(static_cast<float>(ns - glide_ns_) * 1e-9f, 0.1f);
        glide_ns_ = ns;
        const float tau = glide_ == Glide::Scroll ? kScrollGlideS : kPointerGlideS, left = std::exp(-dt / tau);
        const Vec3 m = glide_v_ * (tau * (1 - left) * steady(length(glide_v_)));
        glide_v_ = glide_v_ * left;
        if (glide_ == Glide::Scroll) acc_wheel_ += steps(m, std::fabs(glide_v_.y));
        else acc_x_ += m.x * s_.gain, acc_y_ -= m.y * s_.gain;
        if (length(glide_v_) < 5) glide_ = Glide::None;
    }
    Mouse m = out_;
    m.dx = static_cast<int>(acc_x_), m.dy = static_cast<int>(acc_y_), m.wheel = static_cast<int>(acc_wheel_ * 120);
    acc_x_ -= static_cast<float>(m.dx), acc_y_ -= static_cast<float>(m.dy), acc_wheel_ -= static_cast<float>(m.wheel) / 120;
    if (s_.natural_scroll) m.wheel = -m.wheel;
    out_ = {};
    return m;
}

}  // namespace desk
