// The ten fingertips' last positions on the keyboard: which finger pressed a key, and whether it has lifted. The model
// says when a key is typed, never when it's let go. After UmeFrame (MIT, github.com/Minty245/UmeFrame, surface_keyboard.cpp).
#pragma once

#include "board.h"
#include "vec.h"

#include <vector>

namespace desk {

class Fingers {
public:
    static constexpr int kTips = 2 * kDigits;   // left thumb..little, right thumb..little
    static constexpr float kLiftMm = 8;         // a fingertip this far above where it pressed has let go
    struct Tip {
        int64_t ns = 0;
        Vec3 mm;
    };
    void step(int64_t ns, const Hand hands[2], const Board &b);
    void clear();
    void lowered(float by_mm);   // the keyboard was: the heights are measured from it
    const std::vector<Tip> &past(int tip) const { return tips_[tip]; }   // the last 0.2 s or so, oldest first
    bool now(int tip, int64_t ns) const { return !tips_[tip].empty() && tips_[tip].back().ns == ns; }
    // The fingertip that typed VK and is still down, and where it pressed; -1: none.
    int pressed(int64_t ns, int vk, Vec3 &at) const;
    // How far (mm) a finger that pressed at height PRESSED_Z has come up; over kLiftMm it has let go.
    float raised(int tip, float pressed_z) const;

private:
    std::vector<Tip> tips_[kTips];
};

}  // namespace desk
