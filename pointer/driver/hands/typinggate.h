// Which hands the pointer helper's typing guard holds back (pointer/helper/typing.h), for the hand
// controllers: a hand on a real keyboard is out of range in SteamVR, with nothing pressed, so it
// draws no SteamVR laser and clicks nothing (user, 2026-12-07: "we need to stop the laser from
// activating when hands are detected on the keyboard"). Frametop's own hand ray already backs off
// for typing; the hand controller's laser is SteamVR's and didn't know.
//
// The helper writes $XDG_RUNTIME_DIR/frametop-hands/typing ("typing L R", each 0 or 1, the line it
// sends ft-screens) on a change and every second. A file older than kTypingStale is left over from a
// helper that stopped, and holds nothing back.
#pragma once

#include <cstdio>
#include <string>

namespace fthand {

constexpr double kTypingStale = 3.0;   // s: the helper rewrites the file every second

struct TypingGate {
    bool held[2] = {false, false};   // [left, right]: typing holds this hand back

    // The file's text and how long ago it was written (s; negative: there is no file). Returns
    // whether either hand changed.
    bool Set(const std::string &text, double age) {
        int l = 0, r = 0;
        const bool fresh = age >= 0 && age < kTypingStale && std::sscanf(text.c_str(), "typing %d %d", &l, &r) == 2;
        const bool nl = fresh && l == 1, nr = fresh && r == 1;
        const bool changed = nl != held[0] || nr != held[1];
        held[0] = nl, held[1] = nr;
        return changed;
    }
};

}  // namespace fthand
