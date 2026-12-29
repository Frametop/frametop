// What a VR game's start and end do to the hide/show switch (vr.cpp's g_manual). In the always mode
// the switch hides the screens; in the others, and in the always mode during a game (EffectiveMode),
// it shows them. So a game's start and end turn it back to off, but Hide Screens lasts until you
// show them: a hide from before the game is back after it. With PC games over Steam Link a "game"
// can come and go every few seconds, and each time the screens came back over the app (issue 151).
// A show doesn't last: a game's end leaves only what the mode says.
// Header only, no OpenVR, so its test runs anywhere (screens/tests/hidekeep-test.cpp).
#pragma once

namespace hidekeep {

struct Keep {
    bool brief = false;   // the hide is a gaze calibration's ("hide brief"): its own close shows them again
    bool hidden = false;  // hidden when the game started: hidden again when it ends

    // "hide", "show", "toggle": you decided (or a calibration did, for as long as it's open). `shown`:
    // they showed before. A calibration that finds them hidden leaves that hide yours.
    void Said(bool briefly, bool shown) { brief = briefly && shown; }

    // The visibility mode was set again: back to what it says.
    void Reset() { brief = hidden = false; }

    // A game started or ended: the switch from here on. `wasAlways`, `isAlways`: the switch hid the
    // screens before, and does now.
    bool Flip(bool wasAlways, bool isAlways, bool manual) {
        const bool yours = manual != brief;   // the switch as it was without the calibration's hide
        brief = false;
        if (wasAlways && isAlways) return yours;
        if (wasAlways) return hidden = yours, false;
        if (!isAlways) return false;
        const bool hide = hidden && !yours;   // (not when you showed them during the game)
        hidden = false;
        return hide;
    }
};

}  // namespace hidekeep
