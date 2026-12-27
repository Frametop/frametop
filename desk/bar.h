// The shortcut row above the keys: Ctrl, Alt, Super (each for the next key typed), Copy, Paste, Undo. Meta's model knows
// no keys there, so a tap is read from the fingertips: one came down 12 mm within 0.3 s and stopped.
#pragma once

#include "fingers.h"
#include "keys.h"

#include <vector>

namespace desk {

class ShortcutBar {
public:
    // Every frame; the row's key tapped now, or -1.
    int step(int64_t ns, const Fingers &f);
    // Whether a fingertip is down on the row (or was just now): the model may answer with a number key for it.
    bool busy(int64_t ns, const Fingers &f) const { return ns - tapped_ns_ < 300'000'000 || down(ns, f) >= 0; }
    // What a tap types: a chord (Copy) goes to OUT; Ctrl, Alt and Super latch for the next key, and again lets go.
    void tap(int i, std::vector<Key> &out);
    // Wraps the first key of KEYS in the latched modifiers, which then let go. (Shift alone doesn't use them up.)
    void apply(std::vector<Key> &keys);
    bool latched(int i) const { return i < 3 && latched_[i]; }
    bool any() const { return latched_[0] || latched_[1] || latched_[2]; }
    void clear() { latched_[0] = latched_[1] = latched_[2] = false; }

private:
    int down(int64_t ns, const Fingers &f) const;   // the fingertip that's down there, -1: none
    int64_t tapped_ns_ = -1'000'000'000;
    bool latched_[3]{};
};

}  // namespace desk
