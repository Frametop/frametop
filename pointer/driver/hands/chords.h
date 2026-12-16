// Finger taps as button chords: which fingertips the thumb is touching (index, middle, ring,
// little), or a closed hand, held as one chord until the hand lets go. Plain logic with no OpenVR,
// so pointer/tests/handchords-test.cpp checks it offline.
//
// Contacts: a finger touches when its tip comes within its begin_m of the thumb's tip and lets go past
// its end_m (ft-hands' pinch uses 2 and 4.5 cm: hands/track/pinch.h). Each finger has its own pair,
// frametop.conf's HANDS_TAP_<FINGER>_PRESS and _RELEASE (conf/fttaps.h), set live with SetTap.
// A fist: every fingertip nearer the wrist than fist_begin times its knuckle is; it opens when their
// mean passes fist_end (the gestures file's grip, hands/include/fh_gestures.h). A fist takes over from
// the taps (closing the hand passes the thumb over the fingers).
//
// Chords: fingers that meet the thumb together don't arrive in the same frame. When a contact
// begins that could still grow into a bigger mapped chord (index, with index+middle mapped), the
// chord waits settle_s for the others and takes every finger that touched in that time. A loose
// chord (SetLoose, the scroll's index + middle outside a VR game) is easier to make: once one of its
// fingers touches, the rest join within loose_m, and the wait goes on to loose_s while one is within
// near_m (Frametop's own three-finger scroll used the same: pointer/helper/ft-pointer.cpp). One that
// can't grow is pressed at once. A chord is held until every finger lets go, whatever happens in
// between; a tap shorter than the wait is pressed for one update and released at the next.
// A hand that's lost for lost_s lets go of everything.
//
// Gun grip (SetGunGrip, in VR games: user, 2026-12-06, "grab a gun with a fist, then put your index
// finger and thumb out, and then tap them to ... shoot"): the fist is the middle, ring and little
// fingers alone, so the index and thumb may stay out, and while it's held the index meeting the thumb
// adds the index chord (the trigger) to it: Held() is kFist | kIndex then. The index counts only
// straightened (its curl past fist_begin: in a full fist it's curled and the thumb lies on it), and
// only once it has been off the thumb since the fist closed.
//
// Quiet (SetQuiet, a hand lowered outside a VR game: Lowered below): no chord starts. A hand hanging
// relaxed at the waist curls its thumb onto its index and closes toward a fist, and each was a
// trigger or grip press: SteamVR moves its laser to the controller that pulls a trigger, so the
// resting hand took the laser from the pointing one (user, 2026-12-07: "when I have my hands relaxed
// down at my waist, one of them will take the laser pointer from the other"). A chord held already
// goes on until it lets go, and a contact or fist that began while quiet must open before it counts,
// so raising a curled hand presses nothing.
#pragma once

#include "pose.h"

#include <vector>

namespace fthand {

enum : int { kIndex = 1, kMiddle = 2, kRing = 4, kLittle = 8, kFist = 16 };

struct ChordParams {
    double begin_m[4] = {0.022, 0.022, 0.022, 0.022}, end_m[4] = {0.040, 0.040, 0.040, 0.040};   // index..little
    double fist_begin = 1.2, fist_end = 1.45;
    double settle_s = 0.06;
    double loose_m = 0.035, near_m = 0.05, loose_s = 0.11;
    double lost_s = 0.25;
};

// One hand at one frame.
struct HandSample {
    double t = 0;          // seconds, any clock
    bool tracked = false;
    double tip[4] = {};    // thumb tip to the index, middle, ring and little tips, m
    double curl[4] = {};   // each finger's tip-to-wrist over knuckle-to-wrist
};

// The sample of a fitted hand (HandJoints in any frame).
inline HandSample SampleOf(const Pose joint[21], double t) {
    HandSample s;
    s.t = t, s.tracked = true;
    for (int f = 0; f < 4; ++f) {
        const int k = 5 + 4 * f, tip = k + 3;
        s.tip[f] = md::Length(joint[tip].p - joint[4].p);
        const double knuckle = md::Length(joint[k].p - joint[0].p);
        s.curl[f] = knuckle > 1e-4 ? md::Length(joint[tip].p - joint[0].p) / knuckle : 2;
    }
    return s;
}

class ChordTracker {
public:
    explicit ChordTracker(const ChordParams &p = {}) : p_(p) {}

    // The chords that are mapped (masks): a contact waits only while it could grow into one.
    void SetMapped(std::vector<int> mapped) { mapped_ = std::move(mapped); }
    void SetGunGrip(bool on) { gun_ = on; }
    void SetLoose(int chord) { loose_ = chord; }   // 0 for none
    void SetQuiet(bool on) { quiet_ = on; }
    // finger's (0 index .. 3 little) press and release distances, m. A contact down carries on and
    // ends by the new release.
    void SetTap(int finger, double begin_m, double end_m) { p_.begin_m[finger] = begin_m, p_.end_m[finger] = end_m; }
    const ChordParams &Params() const { return p_; }

    // Feed a frame; returns the chord held now (0 for none).
    int Update(const HandSample &s) {
        if (!s.tracked) {
            if (s.t - lastSeen_ >= p_.lost_s) Reset();
            return Held();
        }
        lastSeen_ = s.t;
        if (state_ == kTap) state_ = kIdle;   // the tap's one update is over
        heldBack_ = false;

        // Contacts and the fist, each with its gap so they don't flicker.
        int touching = 0;
        for (int f = 0; f < 4; ++f) {
            const bool was = contacts_ & (1 << f);
            if (was ? s.tip[f] <= p_.end_m[f] : s.tip[f] < p_.begin_m[f]) touching |= 1 << f;
        }
        bool near = false;   // a finger the loose chord still misses is on its way
        if (loose_ && (state_ == kIdle || state_ == kSettling) && (touching & loose_) && !(touching & ~loose_)) {
            for (int f = 0; f < 4; ++f) {
                if (!(loose_ & ~touching & (1 << f))) continue;
                if (s.tip[f] < p_.loose_m) touching |= 1 << f;
                else if (s.tip[f] < p_.near_m) near = true;
            }
        }
        contacts_ = touching;
        double mean = 0;
        bool allIn = true;
        const int first = gun_ ? 1 : 0;   // the gun grip leaves the index out
        for (int f = first; f < 4; ++f) mean += s.curl[f] / (4 - first), allIn = allIn && s.curl[f] < p_.fist_begin;
        fist_ = fist_ ? mean <= p_.fist_end : allIn;
        // the gun grip's trigger: a straightened index on the thumb, once it has been off it
        const bool indexOn = (contacts_ & kIndex) && s.curl[0] >= p_.fist_begin;
        if (!(gun_ && fist_)) trigger_ = false, triggerArmed_ = false;
        else if (!indexOn) trigger_ = false, triggerArmed_ = true;
        else if (triggerArmed_) trigger_ = true;
        const int now = fist_ ? kFist : contacts_;

        switch (state_) {
        case kIdle:
            if (quiet_ || waitOpen_) {   // quiet, or what touched while quiet hasn't opened yet
                heldBack_ = now && !waitOpen_ && quiet_;
                waitOpen_ = now != 0;
                if (!now) armed_ = true;
                break;
            }
            if (now == kFist) Hold(kFist);
            else if (now && !armed_) break;   // still touching from before a fist: wait for it to open
            else if (now) Start(now, s.t);
            else armed_ = true;
            break;
        case kSettling:
            if (now == kFist) Hold(kFist);
            else if (!now) state_ = kTap;   // came and went: pressed for this update
            else {
                mask_ |= now;
                if (s.t - since_ >= (near ? p_.loose_s : p_.settle_s) || !CouldGrow(mask_)) Hold(mask_);
            }
            break;
        case kHeld:
            if (mask_ == kFist) {
                if (!fist_) state_ = kIdle, mask_ = 0, armed_ = !contacts_;
            } else if (fist_) {
                Hold(kFist);
            } else if (!now) {
                state_ = kIdle, mask_ = 0;
            }
            break;
        case kTap:
            break;
        }
        return Held();
    }

    int Held() const {
        const int held = state_ == kHeld || state_ == kTap ? mask_ : 0;
        return held == kFist && trigger_ ? held | kIndex : held;
    }
    bool Tapped() const { return state_ == kTap; }   // the chord held now is a tap's one update
    // This update a contact or a fist began that quiet held back (for the log).
    bool HeldBack() const { return heldBack_; }
    void Reset() {
        state_ = kIdle, mask_ = 0, contacts_ = 0, fist_ = false, armed_ = true, trigger_ = triggerArmed_ = false;
        waitOpen_ = heldBack_ = false;
    }

private:
    enum State { kIdle, kSettling, kHeld, kTap };
    bool CouldGrow(int mask) const {
        for (int m : mapped_)
            if (m != mask && (m & mask) == mask && !(m & kFist)) return true;
        return false;
    }
    void Start(int mask, double t) {
        mask_ = mask, since_ = t;
        state_ = CouldGrow(mask) ? kSettling : kHeld;
    }
    void Hold(int mask) { mask_ = mask, state_ = kHeld; }

    ChordParams p_;
    std::vector<int> mapped_;
    State state_ = kIdle;
    int mask_ = 0, contacts_ = 0, loose_ = 0;
    bool fist_ = false, armed_ = true;
    bool gun_ = false, trigger_ = false, triggerArmed_ = false;
    bool quiet_ = false, waitOpen_ = false, heldBack_ = false;
    double since_ = 0, lastSeen_ = -1e9;
};

// A hand lowered: its knuckles more than begin_m below the eyes (along the room's up), until they
// come back within end_m. Deliberate taps sat 0.15-0.30 m below the eyes and the resting hand's
// 0.55-0.75 (ft-hands' pinch log, 2026-12-07).
struct LowParams {
    double begin_m = 0.50, end_m = 0.45;
};

class Lowered {
public:
    explicit Lowered(const LowParams &p = {}) : p_(p) {}
    // below: how far the knuckles are under the eyes, m. True while lowered.
    bool Update(double below) {
        low_ = low_ ? below > p_.end_m : below > p_.begin_m;
        return low_;
    }
    bool Low() const { return low_; }

private:
    LowParams p_;
    bool low_ = false;
};

// The pinch-and-drag thumbstick: while its chord is held, the hand's offset from where the chord
// began, on the level plane the head faced then (right and ahead), is the stick: dead_m of it does
// nothing, and range_m more is full deflection. A chord held shorter than tap_s that never moved
// past tap_move_m is a tap, which clicks the stick instead.
//
// Outside a VR game it's the three-finger scroll instead (Frametop's own, which hands lost when they
// took SteamVR's laser, 2026-12-09): the hand's height is the stick's y, SteamVR's laser scrolls with
// it, and no tap clicks (SteamVR makes the stick's click a right click), except the right pinch's
// (buttonmap.h), which is for that: let go within right_s and right_move_m it clicks. Frametop's panels
// scroll with how far the hand moved instead (DragX, DragY: scrolllink.h, screens/handscroll.h).
struct StickParams {
    double dead_m = 0.01, range_m = 0.05;
    double scroll_dead_m = 0.005, scroll_range_m = 0.035;
    double tap_s = 0.3, tap_move_m = 0.015;
    double right_s = 0.6, right_move_m = 0.01;
};

class StickTracker {
public:
    explicit StickTracker(const StickParams &p = {}) : p_(p) {}

    // held: the stick's chord is held. point: the hand in the room. headForward: where the head
    // faces, in the room (+Y up). t: seconds. A tap's click shows for one update after it ends.
    // scroll: a chord that begins now scrolls, at this rate (1; -1 inverts), until it lets go; right:
    // and a tap of it clicks.
    void Update(bool held, Vec3 point, Vec3 headForward, double t, bool scroll = false, double rate = 1, bool right = false) {
        click_ = false;
        if (held && !held_) {
            begin_ = point, since_ = t, moved_ = false, scroll_ = scroll, rightClick_ = right;
            Vec3 f{headForward.x, 0, headForward.z};
            f = md::Length(f) > 1e-6 ? md::Normalize(f) : Vec3{0, 0, -1};
            ahead_ = f, right_ = md::Cross(f, {0, 1, 0});
        }
        if (held) {
            const Vec3 d = point - begin_;
            const double ax = md::Dot(d, right_), ay = scroll_ ? d.y : md::Dot(d, ahead_);
            dragX_ = ax, dragY_ = ay;
            const double len = std::sqrt(ax * ax + ay * ay);
            if (len > (scroll_ ? p_.right_move_m : p_.tap_move_m)) moved_ = true;
            if (scroll_) {
                x_ = ScrollAxis(ax, rate), y_ = ScrollAxis(ay, rate);
            } else {
                const double k = len > p_.dead_m ? std::fmin(1.0, (len - p_.dead_m) / p_.range_m) / len : 0;
                x_ = ax * k, y_ = ay * k;
            }
        } else {
            if (held_ && (!scroll_ || rightClick_) && !moved_ && t - since_ <= (scroll_ ? p_.right_s : p_.tap_s)) click_ = true;
            x_ = y_ = dragX_ = dragY_ = 0;
        }
        held_ = held;
    }
    // A tap too short for Update to see held: a click. right: the right pinch's.
    void Tap(bool right = false) { click_ = true, rightClick_ = right; }

    double X() const { return x_; }
    double Y() const { return y_; }
    bool Touched() const { return held_; }
    bool Click() const { return click_; }
    // ...of the right pinch: SteamVR's right click, not the thumbstick chord's press.
    bool RightClick() const { return click_ && rightClick_; }
    bool Scrolling() const { return held_ && scroll_; }
    // How far the hand is from where the chord began, m: right, and up (a drag's: ahead).
    double DragX() const { return dragX_; }
    double DragY() const { return dragY_; }

private:
    // One axis of the scroll, each with its own dead zone: up and down doesn't drift sideways.
    double ScrollAxis(double v, double rate) const {
        const double a = std::fmin(1.0, std::fmax(0.0, std::fabs(v) - p_.scroll_dead_m) / p_.scroll_range_m) * rate;
        return std::fmin(1.0, std::fmax(-1.0, v < 0 ? -a : a));
    }

    StickParams p_;
    bool held_ = false, moved_ = false, click_ = false, scroll_ = false, rightClick_ = false;
    Vec3 begin_, ahead_{0, 0, -1}, right_{1, 0, 0};
    double since_ = 0, x_ = 0, y_ = 0, dragX_ = 0, dragY_ = 0;
};

}  // namespace fthand
