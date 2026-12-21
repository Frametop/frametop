// The laser's height limit: a hand low enough has no laser, whatever it's doing. The pointer helper's
// side of "Laser height limit" in ft-pointer.cpp. Header-only and free of OpenVR, so
// pointer/tests/laserfloor-test.cpp can drive it with made-up hands.
//
// User, 2026-12-20: "the typing is still being stolen by laser pointers when we don't properly detect a
// keyboard ... a toggle (which can be bound to quick actions) that disables the laser at a certain Y
// depth that the user can configure". typing.h works out who is typing from keys, the posture and the
// mouse; this asks nothing but the height, so it holds for a keyboard Frametop never hears from.
//
// The height is the palm's under the eyes as they'd be with the head level (LevelEyeY): looking down at
// the keys drops the headset 5 to 10 cm, which would bring the hands on them back over the limit.
//
// A hand at the limit or lower has no laser at once, and gets it back once it's `back` over the limit, so
// one resting right at it doesn't flicker. A pinch or grip begun over the limit is let finish under it
// (a panel dragged low stays held); one that begins as the hand gets there is a thumb on the keys. A hand the
// cameras lose keeps what it had until it's seen again.
#pragma once

namespace laserfloor {

struct Params {
    bool on = false;       // POINTER_LASER_FLOOR
    double below = 0.50;   // POINTER_LASER_FLOOR_CM: the limit, this far under the level eyes (m)
    double back = 0.04;    // a hand gets its laser back this far over it (m)
};

// How high the eyes would be with the head level: the headset's height, its tilt about the neck (10 cm
// under the eyes and 8 cm behind them, fh_ray.h's Params::neck) taken out. fwdY, upY: the vertical parts
// of the head's forward and up.
inline double LevelEyeY(double headY, double fwdY, double upY) {
    constexpr double kDown = 0.10, kBehind = 0.08;
    return headY - upY * kDown - fwdY * kBehind + kDown;
}

class Floor {
public:
    // With the limit off no hand is low, so it has the limit itself, not the way back over it, when it's switched on.
    void SetParams(const Params &p) {
        p_ = p;
        if (!p.on) low_[0] = low_[1] = false;
    }
    // Side s's hand in a hands frame: its palm this far under the level eyes, holding a pinch or grip or not.
    // True when that took its laser or gave it back.
    bool Hand(int s, double belowM, bool holding) {
        const bool was = low_[s], held = (held_[s] || button_[s]) && holding;   // (since the last frame at least, which had a laser)
        unseen_[s] = 0;
        held_[s] = holding;   // (with the limit off too: a drag goes on when it's switched on)
        if (!p_.on || (!was && held)) return false;
        low_[s] = belowM >= (was ? p_.below - p_.back : p_.below);
        return low_[s] != was;
    }
    // ...not in this one. Gone this long, what it held is over: seen again down on the keys, a pinch is a new one.
    void Unseen(int s) {
        if (unseen_[s] < kGoneFrames && ++unseen_[s] == kGoneFrames) held_[s] = button_[s] = false;
    }
    // Side s's hand controller has a button down or not, between hands frames (it comes on its own): begun where the
    // last frame saw the hand, so over the limit unless it was low.
    void Button(int s, bool down) { button_[s] = down && (button_[s] || (!low_[s] && unseen_[s] < kGoneFrames)); }
    // Side s's hand may have no laser now.
    bool Low(int s) const { return p_.on && s >= 0 && s <= 1 && low_[s]; }

private:
    static constexpr int kGoneFrames = 10;   // (a few lost in the middle of a drag don't end it)
    Params p_;
    bool low_[2] = {false, false};
    bool held_[2] = {false, false};     // it held something in the last frame that saw it
    bool button_[2] = {false, false};   // a button of its has been down since it was over the limit
    int unseen_[2] = {kGoneFrames, kGoneFrames};   // hands frames since one saw it
};

}  // namespace laserfloor
