// Which hands the pointer helper's typing guard holds back (pointer/helper/typing.h), for the hand
// controllers: a hand on a real keyboard is out of range in SteamVR, with nothing pressed, so it
// draws no SteamVR laser and clicks nothing (user, 2026-12-07: "we need to stop the laser from
// activating when hands are detected on the keyboard"). Frametop's own hand ray already backs off
// for typing; the hand controller's laser is SteamVR's and didn't know.
//
// Quiet hands (user, 2026-12-07: "when nudging with the laser pointer or using the eye tracking it
// turns the laser pointer on the hands off. This shouldn't be the case in games"): outside games, the
// helper also quiets the hands whose work Frametop's pointer already does. That's both hands in gaze
// mode with gaze pinches (a pinch clicks at the gaze, so the hand's trigger would click twice), and a
// hand whose Frametop ray is on a Frametop panel or holds a pinch. A quiet hand is out of range the
// same way, so one hand never shows two lasers. A hand pointing at SteamVR's own panels isn't quiet:
// Frametop's ray passes through them, so its SteamVR laser is the only way it works them.
//
// The helper writes $XDG_RUNTIME_DIR/frametop-hands/typing ("typing L R quiet L R", each 0 or 1;
// "typing L R" is the line it sends ft-screens) on a change and every second. A line without the
// quiet pair (an older helper) quiets nothing. A file older than kTypingStale is left over from a
// helper that stopped, and holds nothing back.
#pragma once

#include <cstdio>
#include <string>

namespace fthand {

constexpr double kTypingStale = 3.0;   // s: the helper rewrites the file every second

struct TypingGate {
    bool held[2] = {false, false};    // [left, right]: typing holds this hand back
    bool quiet[2] = {false, false};   // [left, right]: Frametop's pointer does this hand's work (above)

    // The file's text and how long ago it was written (s; negative: there is no file). Returns
    // whether either hand changed.
    bool Set(const std::string &text, double age) {
        int l = 0, r = 0, ql = 0, qr = 0;
        const int n = age >= 0 && age < kTypingStale
                          ? std::sscanf(text.c_str(), "typing %d %d quiet %d %d", &l, &r, &ql, &qr) : 0;
        const bool fresh = n >= 2, both = n == 4;
        const bool nl = fresh && l == 1, nr = fresh && r == 1, nql = both && ql == 1, nqr = both && qr == 1;
        const bool changed = nl != held[0] || nr != held[1] || nql != quiet[0] || nqr != quiet[1];
        held[0] = nl, held[1] = nr, quiet[0] = nql, quiet[1] = nqr;
        return changed;
    }
};

}  // namespace fthand
