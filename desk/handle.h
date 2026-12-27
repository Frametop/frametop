// The handle beside the keyboard: pinch it and drag to move the keyboard over the desk, turning the hand turns it. The
// height stays the desk's.
#pragma once

#include "board.h"
#include "layout.h"

namespace desk {

class Handle {
public:
    // Every frame with the hands; B moves while a hand drags. True when a drag just ended.
    bool step(int64_t ns, const Hand hands[2], bool pad_right, Board &b);
    int hand() const { return hand_; }   // the hand that drags, -1: none
    void clear() { hand_ = -1, closing_[0] = closing_[1] = 0; }

private:
    int hand_ = -1, closing_[2]{}, opening_ = 0;
    int64_t last_ = 0;
    Board from_;
    Vec3 pinch0_, pinch_;
    float turn0_ = 0, turn_ = 0;
};

}  // namespace desk
