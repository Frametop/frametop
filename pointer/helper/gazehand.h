// Gaze + hands: with gaze mode and POINTER_HANDS both on, the eyes aim and the hands click (Vision
// Pro style), and a pinch held and moved nudges the pointer with low sensitivity. The pointer helper's
// side of "Gaze pinch" in ft-pointer.cpp. Header-only and free of OpenVR, so
// pointer/tests/gazehand-test.cpp can drive it with made-up gaze and hand samples.
//
// Ray: in gaze mode the hand ray stays off (POINTER_GAZE_HAND_RAY=0, the default), so every pinch is
// a gaze pinch; 1 keeps the ray beside the gaze (RayAllowed).
//
// Gaze lock: where a pinch clicks. ft-hands sees a pinch once the tips are within begin_m, and by the
// time it's read (its latency, and up to 60 ms waiting for ft-screens' near report) the eyes may have
// moved on: to the next target, or down to the hand. So the click goes where you looked just before
// the fingers began to close: the newest gaze sample that came at least lead (75 ms) before the
// begin's capture time. ft-gazed's samples come with the eye tracker's own delay on top, so the look
// itself is a little older still, and its fixation lock (the running mean of the fixation) holds
// steady through a fixation, so a sample anywhere in it will do. None within stale (0.15 s) before
// that (a blink, the service stopped): the oldest one between then and the begin; none at all: no
// lock, and the pointer stays where the gaze last put it.
//
// Nudge: how far the pinch point has slid across the view since the begin (Slide): across, along the
// head's right at the begin made level, and up, along the room's up; not toward or away from you. In
// degrees as seen from kSlideReach (0.45 m), so a slide moves the pointer the same wherever the hand
// is. Not its direction from the eye (until 2026-12-07): a hand low beside you, where hands rest at a
// desk, turns that direction by tens of degrees as it reaches forward (a pinch begun level with
// the eyes and 40 cm below them came 30 cm forward and swung the pointer 16 deg, and the click taught the
// eye tracker a 7.7 deg error it didn't have). Nothing moves until it has slid deadzone (4 deg,
// POINTER_GAZE_PINCH_DEADZONE; about 3 cm): a tap's jitter, the pinch point shifting as the fingers
// close, and a hand drifting while you look don't nudge. Past it, the pointer follows at gain (0.3,
// POINTER_GAZE_PINCH_GAIN) times the slide from that point on, so it doesn't jump when the nudge
// engages.
//
// The mouse during a pinch (Shift): its moves add to the hand's, before and after the nudge engages
// (until 2026-12-07 the hand's next step put the pointer back where the hand alone had it).
//
// Hold: a pinch held inside the dead zone for hold (POINTER_GAZE_HOLD, 0.5 s) becomes a real press
// at the locked point, and the hand drags from there: past dragDeadzone (0.5 deg) at dragGain
// (POINTER_GRIP_GAIN, 1). A pinch that has nudged only clicks, as the mouse's held-back press does
// once it has moved. A middle pinch (the right button) never becomes a press.
//
// Frametop's drag controls (2026-10-10, Vision Pro-style resize from any corner): a pinch whose
// pointer is on a screen's resize handle or grab bar (frametop.controls.K.resize, frametop.controls.K.bar;
// FrameControl in ft-pointer.cpp) is a press after controlHold (0.12 s,
// POINTER_GAZE_CONTROL_HOLD) still, not hold, and the hand drags; one let go sooner still clicks (a
// click on the bar opens its menu, Option C).
//
// Two-hand press (user, 2026-10-11: "tap nudge into the right spot, and then tap with the other hand to
// drag"): while one hand's pinch is held back (aiming, or nudged into place), the other hand's index tap
// presses the left button where the pointer is (Chord), a middle tap the right (PressNow); the first hand
// drags until it lets go; the tap itself clicks nothing (the helper, POINTER_GAZE_TWO_HAND).
//
// Right-drag (off by default, POINTER_GAZE_RIGHT_DRAG > 0): an index pinch that begins within that many
// seconds of the other hand's index tap presses the right button at once, at its gaze lock (PressNow).
// The chord below is off unless POINTER_GAZE_CHORD=1.
//
// Scroll (user, 2026-10-11): a pinch with the thumb on both the index and middle tips (each within
// POINTER_GAZE_SCROLL_GAP, 3 cm, at the begin or within 0.25 s of it) scrolls where you looked: the
// stick deflects with the pinch point's displacement from the begin (0.5 cm dead zone, full at 4 cm),
// up and down and across, times POINTER_GAZE_SCROLL (1). No click, no nudge, no press.
//
// Chord: both buttons held, as with both of a mouse's (user, 2026-10-10). While one hand's index
// pinch is held (held back, nudged, or pressed), an index pinch by the other hand presses the right
// button, and holds it until that pinch ends; the first hand's left button stays down until its own
// pinch ends. A first pinch still held back becomes a real left press at once, where the pointer is
// (the lock, or where its nudge took it: a nudge is then a lesson, as for a click), without waiting
// out the hold, so the chord is always left and right down together. The right press goes out 30 ms
// after a left press the chord made (ChordButton), so the left lands first. Both press where the
// pointer is, not where the eyes are now. The first hand drags while it's held; if it lets go first,
// the second hand drags from there (Take). A quick second pinch is a right click during the left's
// press (released 40 ms on). A chord's hand lost (or the chord cut short) releases its button. A
// middle pinch stays a right click on its own; one by the other hand during a pinch is ignored, as is
// a third pinch. Typing holds the chord's pinch back like any other: the helper asks typing.h before
// a pinch can be the chord's (a hand on the keyboard, or keys within POINTER_PINCH_TYPING and the
// hand not lifted off them).
//
// Times are seconds on one steady clock (CLOCK_MONOTONIC: ft-hands' capture times as seconds).
// Angles are degrees: the gaze's head-relative as ft-gazed sends it (yaw +left, pitch +up), the
// pointer's and the hand's in the room.
#pragma once

#include "../../screens/posemath.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <deque>
#include <string>

namespace gazehand {

struct Params {
    double deadzone = 4.0;      // POINTER_GAZE_PINCH_DEADZONE: slide degrees before a nudge
    double gain = 0.3;          // POINTER_GAZE_PINCH_GAIN: pointer degrees per slide degree
    double hold = 0.5;          // POINTER_GAZE_HOLD: held still this long, a real press
    double controlHold = 0.12;  // POINTER_GAZE_CONTROL_HOLD: ...on one of Frametop's drag controls
    double dragDeadzone = 0.5;  // after the press (the grip's)
    double dragGain = 1.0;      // POINTER_GRIP_GAIN
    double lead = 0.075;        // gaze lock: the newest sample at least this long before the begin
    double stale = 0.15;        // ... and at most this much older than that
};

// The hand ray may show: with gaze mode on, only with POINTER_GAZE_HAND_RAY=1.
inline bool RayAllowed(bool rayOn, bool gazeOn, bool gazeHandRay) { return rayOn && (!gazeOn || gazeHandRay); }

// A nudge's slide (see "Nudge" at the top): where the pinch point p is across the view from the
// begin's eye e, in degrees as seen from kSlideReach: (sy, sp), yaw +left and pitch +up as the
// pointer's. right: the head's right at the begin (in the room, y up); only its level part counts.
// False with the head looking straight up or down (no level right).
constexpr double kSlideReach = 0.45;  // m: about where a hand pinches, so 4 deg is about 3 cm
inline bool Slide(const double p[3], const double e[3], const double right[3], double &sy, double &sp) {
    const double rl = std::hypot(right[0], right[2]);
    if (rl < 1e-6) return false;
    const double across = ((p[0] - e[0]) * right[0] + (p[2] - e[2]) * right[2]) / rl;
    sy = -across / kSlideReach * 180 / M_PI;
    sp = (p[1] - e[1]) / kSlideReach * 180 / M_PI;
    return true;
}

// Why a gaze pinch doesn't begin, for its log line, or nullptr. The helper has already checked
// what holds for every gesture (hands allowed, typing: typing.h, a controller on that side,
// ft-screens' near claims). The old key guard (no pinch within POINTER_PINCH_TYPING of a key) is
// typing.h's now: per hand, and a hand lifted off the keys is free at once.
struct Situation {
    bool busy = false;        // a press or a hold is already going (the mouse's, a key's, a hand's)
    bool active = true;       // the pointer is awake (the first gesture only wakes it)
};
inline const char *Refused(const Situation &s) {
    if (s.busy) return "ignored (a press is already held)";
    if (!s.active) return "it woke the pointer, no click";
    return nullptr;
}

// One gaze sample as it came from ft-gazed: corrected and raw, head-relative; t is when it came.
struct GazeSample {
    double t = 0, hy = 0, hp = 0, rhy = 0, rhp = 0;
};

class GazeHistory {
public:
    void Add(const GazeSample &s) {
        h_.push_back(s);
        while (!h_.empty() && h_.front().t < s.t - 1.0) h_.pop_front();
    }
    // The gaze a pinch that began at tBegin clicks at (see "Gaze lock" at the top). age: how long
    // before the begin it came.
    bool Lock(double tBegin, const Params &p, GazeSample &out, double &age) const {
        const double want = tBegin - p.lead;
        const GazeSample *pick = nullptr;
        for (auto it = h_.rbegin(); it != h_.rend(); ++it) {
            if (it->t > want + 1e-9) continue;
            if (it->t >= want - p.stale - 1e-9) pick = &*it;
            break;
        }
        if (!pick)
            for (const GazeSample &s : h_)
                if (s.t >= want - p.stale - 1e-9 && s.t <= tBegin + 1e-9) {
                    pick = &s;
                    break;
                }
        if (!pick) return false;
        out = *pick, age = tBegin - pick->t;
        return true;
    }
    // How far the raw gaze strayed (degrees, the largest from its mean) over [t0, t1], or < 0
    // with fewer than n samples there: a mouse click's glance lesson wants the eyes held still on
    // what it clicked (ft-pointer.cpp, "Glance").
    double Spread(double t0, double t1, int n = 3) const {
        double sy = 0, sp = 0;
        int k = 0;
        for (const GazeSample &s : h_)
            if (s.t >= t0 - 1e-9 && s.t <= t1 + 1e-9) sy += s.rhy, sp += s.rhp, ++k;
        if (k < n) return -1;
        sy /= k, sp /= k;
        double worst = 0;
        for (const GazeSample &s : h_)
            if (s.t >= t0 - 1e-9 && s.t <= t1 + 1e-9) worst = std::max(worst, std::hypot(s.rhy - sy, s.rhp - sp));
        return worst;
    }
    void Clear() { h_.clear(); }

private:
    std::deque<GazeSample> h_;
};

// One gaze pinch, from its begin to its end.
class Pinch {
public:
    enum class Phase { Off, Aim, Nudge, Press };

    // A pinch began at t: the pointer locked at (yaw, pitch), the pinch point seen from the eye at
    // (hy, hp). right: a middle pinch. lockAge: the gaze lock's age (s), < 0 without one.
    // (sy, sp): the pinch point's slide (Slide) at the begin; without them, the nudge goes by the
    // angles as the drag does.
    void Begin(const Params &p, double t, double yaw, double pitch, double hy, double hp, bool right, double lockAge) {
        Begin(p, t, yaw, pitch, hy, hp, hy, hp, right, lockAge);
    }
    void Begin(const Params &p, double t, double yaw, double pitch, double hy, double hp, double sy, double sp, bool right,
               double lockAge) {
        *this = Pinch();
        p_ = p, phase_ = Phase::Aim, right_ = right, t0_ = t, lockAge_ = lockAge;
        yaw_ = yaw, pitch_ = pitch;
        refY_ = lastHy_ = hy, refP_ = lastHp_ = hp;
        refSy_ = lastSy_ = sy, refSp_ = lastSp_ = sp;
    }
    bool On() const { return phase_ != Phase::Off; }
    Phase State() const { return phase_; }
    bool Right() const { return right_; }
    double Yaw() const { return yaw_; }
    double Pitch() const { return pitch_; }
    double Moved() const { return moved_; }      // the nudge's path (deg), before any press
    double Dragged() const { return dragged_; }  // the drag's path (deg), after the press
    double LockAge() const { return lockAge_; }
    double Began() const { return t0_; }
    std::string pressHit;  // what the press landed on (the helper's, for the log)

    // A hands frame: where the pinch point is now, seen from the eye at the begin (hy, hp), and its
    // slide (sy, sp; Slide). A nudge goes by the slide, a drag once pressed by the angles. True when
    // the pointer moved (Yaw, Pitch).
    bool Hand(double hy, double hp) { return Hand(hy, hp, hy, hp); }
    bool Hand(double hy, double hp, double sy, double sp) {
        if (phase_ == Phase::Off) return false;
        lastHy_ = hy, lastHp_ = hp, lastSy_ = sy, lastSp_ = sp;
        const bool press = phase_ == Phase::Press;
        const double y = press ? hy : sy, p = press ? hp : sp;
        double &ry = press ? refY_ : refSy_, &rp = press ? refP_ : refSp_;
        const double dy = std::remainder(y - ry, 360.0), dp = p - rp;
        if (!engaged_) {
            if (std::hypot(dy, dp) <= (press ? p_.dragDeadzone : p_.deadzone)) return false;
            engaged_ = true;
            ry = y, rp = p;  // from here, so the pointer doesn't jump
            startY_ = yaw_, startP_ = pitch_;
            if (!press) phase_ = Phase::Nudge;
            return false;
        }
        const double gain = press ? p_.dragGain : p_.gain;
        const double ny = std::remainder(startY_ + gain * dy, 360.0);
        const double np = std::clamp(startP_ + gain * dp, -posemath::kPitchClampDeg, posemath::kPitchClampDeg);
        const double step = std::hypot(std::remainder(ny - yaw_, 360.0), np - pitch_);
        if (step <= 0) return false;
        (press ? dragged_ : moved_) += step;
        yaw_ = ny, pitch_ = np;
        return true;
    }

    // The mouse moved the pointer during the pinch (see "The mouse during a pinch" at the top): the
    // hand's nudge or drag goes on from there. Before a press it's a nudge: the pinch only clicks.
    void Shift(double dyaw, double dpitch) {
        if (phase_ == Phase::Off) return;
        const double ny = std::remainder(yaw_ + dyaw, 360.0);
        const double np = std::clamp(pitch_ + dpitch, -posemath::kPitchClampDeg, posemath::kPitchClampDeg);
        const double step = std::hypot(std::remainder(ny - yaw_, 360.0), np - pitch_);
        if (step <= 0) return;
        startY_ = std::remainder(startY_ + (ny - yaw_), 360.0), startP_ += np - pitch_;
        yaw_ = ny, pitch_ = np;
        if (phase_ == Phase::Press) {
            dragged_ += step;
        } else {
            moved_ += step;
            phase_ = Phase::Nudge;
        }
    }

    // Each frame: true once, when a pinch held inside the dead zone for hold (controlHold with the pointer
    // on one of Frametop's drag controls) becomes a real press.
    bool Promote(double t, bool onControl = false) {
        const double hold = onControl ? std::min(p_.hold, p_.controlHold) : p_.hold;
        if (phase_ != Phase::Aim || right_ || t - t0_ < hold - 1e-9) return false;
        phase_ = Phase::Press;
        engaged_ = false;
        refY_ = lastHy_, refP_ = lastHp_;  // the drag counts from the hand now
        pressAt_ = t;
        return true;
    }

    // The chord (see the top), on the left's pinch: the other hand pinched. Held back (aiming or
    // nudged), it becomes a real press now, where the pointer is, and the hand drags from there; true
    // when it did (the helper presses the left button, then the right).
    // (right: the other hand's pinch holds the right button too; false: the two-hand press, the left alone)
    bool Chord(double t, bool right = true) {
        if (phase_ == Phase::Off || right_) return false;
        if (right) ++chords_;
        if (phase_ == Phase::Press) return false;
        phase_ = Phase::Press;
        engaged_ = false;
        refY_ = lastHy_, refP_ = lastHp_;
        pressAt_ = t, byChord_ = true;
        return true;
    }
    // The chord's own pinch: the right button, pressed where the pointer is (no lock, no nudge, no
    // hold). Its hand is only followed (Track) while the left's pinch drags; once that lets go, it
    // drags from where the pointer is (Take, then Hand).
    void BeginChord(const Params &p, double t, double yaw, double pitch, double hy, double hp) {
        Begin(p, t, yaw, pitch, hy, hp, true, -1);
        phase_ = Phase::Press, chord_ = true, pressAt_ = t;
    }
    void Track(double hy, double hp) {
        if (phase_ != Phase::Off) lastHy_ = hy, lastHp_ = hp;
    }
    void Take(double yaw, double pitch) {
        yaw_ = yaw, pitch_ = pitch;
        engaged_ = false;
        refY_ = lastHy_, refP_ = lastHp_;
    }
    // Right-drag (see the top): pressed now, the right button, the other hand's tap `after` s before.
    void PressNow(double t, double after) {
        if (phase_ == Phase::Off) return;
        phase_ = Phase::Press, right_ = true, byTap_ = true, tapAfter_ = after;
        engaged_ = false;
        refY_ = lastHy_, refP_ = lastHp_;
        pressAt_ = t;
    }
    bool ByTap() const { return byTap_; }   // a right-drag (PressNow): an index pinch with the right button
    bool IsChord() const { return chord_; }  // the chord's own pinch (the right button)
    bool ByChord() const { return byChord_; }  // the left's, pressed by a chord rather than the hold
    int ChordCount() const { return chords_; }  // the other hand's right presses during it

    // What it did, for its log line ("pinch right: " + this). lost: it ended without a click (why
    // says what); hit: what the click landed on; lesson: what the helper sent the gaze service for
    // it ("a lesson", "the quick check", or "" for nothing).
    std::string Says(double t, bool lost, const std::string &why, const std::string &hit, const std::string &lesson) const {
        char b[400];
        const std::string on = hit.empty() ? "nothing" : hit;
        char gaze[48] = "no fresh gaze: where the pointer was";
        if (lockAge_ >= 0) std::snprintf(gaze, sizeof gaze, "gaze %.0f ms before", lockAge_ * 1000);
        const double held = t - t0_;
        const char *button = right_ ? "right click" : "clicked";
        char drag[40] = "";
        if (dragged_ > 0) std::snprintf(drag, sizeof drag, "dragged %.1f deg, ", dragged_);
        if (byTap_) {
            const std::string pressed = pressHit.empty() ? "nothing" : pressHit;
            char after[64] = "the other hand's middle tap";
            if (tapAfter_ > 0) std::snprintf(after, sizeof after, "the other hand tapped %.2f s before", tapAfter_);
            std::snprintf(b, sizeof b, "the right button held (%s) on %s, %snudged %.1f deg first, let go%s%s (held %.2f s; %s)",
                          after, pressed.c_str(), drag, moved_, lost ? ": " : "", lost ? why.c_str() : "", held, gaze);
        } else if (chord_) {
            const std::string pressed = pressHit.empty() ? "nothing" : pressHit;
            std::snprintf(b, sizeof b, "the right button with the other hand's press, on %s, %slet go%s%s (held %.2f s)",
                          pressed.c_str(), drag, lost ? ": " : "", lost ? why.c_str() : "", held);
        } else if (phase_ == Phase::Press) {
            const std::string pressed = pressHit.empty() ? "nothing" : pressHit;
            char how[160];
            if (!byChord_) {
                std::snprintf(how, sizeof how, "held still %.2f s; %s", pressAt_ - t0_, gaze);
            } else if (moved_ >= 0.2) {
                std::snprintf(how, sizeof how, "the other hand pinched after %.2f s, nudged %.1f deg; %s; %s",
                              pressAt_ - t0_, moved_, lesson.empty() ? "not learned" : lesson.c_str(), gaze);
            } else {
                std::snprintf(how, sizeof how, "the other hand pinched after %.2f s; %s", pressAt_ - t0_, gaze);
            }
            char chords[48] = "";
            if (chords_ == 1) std::snprintf(chords, sizeof chords, ", with the right button");
            else if (chords_ > 1) std::snprintf(chords, sizeof chords, ", with the right button %d times", chords_);
            std::snprintf(b, sizeof b, "became a press on %s (%s), %slet go%s%s (held %.2f s%s)", pressed.c_str(), how,
                          drag, lost ? ": " : "", lost ? why.c_str() : "", held, chords);
        } else if (lost) {
            std::snprintf(b, sizeof b, "no click: %s (%s, held %.2f s)", why.c_str(), gaze, held);
        } else if (moved_ < 0.2) {
            std::snprintf(b, sizeof b, "%s at the gaze on %s (%s, held %.2f s)", button, on.c_str(), gaze, held);
        } else {
            std::snprintf(b, sizeof b, "nudged %.1f deg, then %s on %s (%s; %s, held %.2f s)", moved_,
                          right_ ? "a right click" : "clicked", on.c_str(),
                          lesson.empty() ? "not learned" : lesson.c_str(), gaze, held);
        }
        return b;
    }

private:
    Params p_;
    Phase phase_ = Phase::Off;
    bool right_ = false, engaged_ = false, chord_ = false, byChord_ = false, byTap_ = false;
    double tapAfter_ = 0;
    int chords_ = 0;
    double t0_ = 0, pressAt_ = 0, lockAge_ = -1;
    double yaw_ = 0, pitch_ = 0, startY_ = 0, startP_ = 0;
    double refY_ = 0, refP_ = 0, lastHy_ = 0, lastHp_ = 0;
    double refSy_ = 0, refSp_ = 0, lastSy_ = 0, lastSp_ = 0;  // the nudge's, by the slide
    double moved_ = 0, dragged_ = 0;
};

// A tap that arms the right-drag (see the top): the side and when, -1 none.
struct TapArm {
    int side = -1;
    double t = 0;
    // An index pinch by `side` beginning at t: a right-drag?
    bool Arms(int pinchSide, double now, double window) const {
        return window > 0 && side >= 0 && pinchSide != side && now - t >= 0 && now - t <= window;
    }
};

// The stick deflection for a scroll (and the ray's middle-pinch scroll): the hand's displacement v (m)
// past 0.5 cm, full at 4 cm, times gain, in steps of 0.05 (fewer datagrams).
inline double ScrollAxis(double v, double gain) {
    const double a = std::clamp((std::fabs(v) - 0.005) / 0.035, 0.0, 1.0) * gain;
    return std::clamp(std::round((v < 0 ? -a : a) * 20) / 20, -1.0, 1.0);
}

// A pinch that began makes a chord (see the top): an index pinch (not middle) by the other hand
// while held, the hand's gaze pinch on heldSide, is an index pinch, and no chord is held yet.
inline bool Chordable(const Pinch &held, int heldSide, int side, bool middle, bool chordHeld) {
    return held.On() && !held.Right() && !held.IsChord() && heldSide >= 0 && side != heldSide && !middle &&
           !chordHeld;
}

// The chord's right button as the helper sends it (see the top): pressed once due (30 ms after a left
// press the chord made, else at once), held until its pinch ends; a pinch that ended before its press
// went out still clicks (released 40 ms on), and one lost before it presses nothing.
class ChordButton {
public:
    void Begin(double t, bool afterLeft) {
        *this = ChordButton();
        on_ = true, dueAt_ = t + (afterLeft ? 0.03 : 0);
    }
    bool On() const { return on_; }
    bool Down() const { return down_; }
    bool Finished() const { return on_ && done_; }  // over: its log line, then Reset
    bool Pressed() const { return pressed_; }      // its press went out (at some point)
    void Reset() { *this = ChordButton(); }
    // Each frame: 1 press it now, -1 release it now, 0 nothing.
    int Tick(double t) {
        if (!on_ || done_) return 0;
        if (!down_ && t >= dueAt_ - 1e-9) {
            down_ = pressed_ = true, downAt_ = t;
            return 1;
        }
        if (down_ && ended_ && t >= downAt_ + 0.04 - 1e-9) {
            down_ = false, done_ = true;
            return -1;
        }
        return 0;
    }
    // Its pinch ended (lost: the hand was lost, or the chord was cut short): -1 release it now, or 0.
    int End(bool lost) {
        if (!on_ || done_) return 0;
        if (down_ && (lost || !ended_)) {
            down_ = false, done_ = true;
            return -1;
        }
        if (lost) done_ = true;  // never pressed: nothing to release
        else ended_ = true;      // a tap: its press, then the release 40 ms on (Tick)
        return 0;
    }

private:
    bool on_ = false, down_ = false, pressed_ = false, ended_ = false, done_ = false;
    double dueAt_ = 0, downAt_ = 0;
};

}  // namespace gazehand
