// The desk keyboard: hands in, keys out. It holds the parts together: the model's reading (reader.h), the fingers that
// typed (fingers.h), held keys and Caps (holds.h), slides (slide.h), the shortcut row (bar.h) and the desk's height
// (board.h). It draws nothing and sends nothing.
#pragma once

#include "bar.h"
#include "board.h"
#include "fingers.h"
#include "holds.h"
#include "keys.h"
#include "reader.h"
#include "slide.h"

#include <vector>

namespace desk {

class Keyboard {
public:
    KeyReader reader;
    const Board &board() const { return board_; }
    void place(const Board &b, std::vector<Key> &out);
    // One frame. HANDS[k].seen: that hand types (not on the touchpad); AT: its points for the desk's height, wherever it
    // is on the desk. The keys typed go to OUT. True when the height was corrected (board() moved).
    bool step(int64_t ns, const Hand hands[2], Vec3 head_back, std::vector<Key> &out);
    // A fingertip pressed the touchpad this far below the keyboard: it shows the desk's height too.
    bool touched(float down_mm) { return lower(height_.pressed(down_mm)); }
    bool watch(int64_t ns, int hand, const HandPoints &p) { return lower(height_.watch(ns, hand, board_, p)); }
    void stop(std::vector<Key> &out);   // the hands are gone: nothing stays down

    // For drawing
    int sliding() const { return slide_.sliding(); }
    int held() const { return holds_.held(); }
    const ShortcutBar &bar() const { return bar_; }
    int bar_tapped = -1;   // the shortcut tapped in the last step, -1: none

private:
    bool lower(float down_mm);
    Board board_;
    DeskHeight height_;
    Fingers fingers_;
    Holds holds_;
    CapsTap caps_;
    Slide slide_;
    ShortcutBar bar_;
};

// Whether a hand is at the keyboard or the touchpad beside it: typing, resting or hovering just above. WAS: it was in the
// last frame (a little slack before it counts as gone).
bool at_desk(const Board &b, const HandPoints &p, bool was, bool pad_right);
// Whether the finger of this hand that's about to press is over a key (as Enter, from the touchpad's hand).
bool over_keys(const Board &b, const HandPoints &p);

}  // namespace desk
