// Slides: press Space and slide along it to move the text cursor, or press Backspace and slide left to highlight words.
// After UmeFrame's swipes (MIT, github.com/Minty245/UmeFrame, surface_keyboard.cpp).
#pragma once

#include "fingers.h"
#include "keys.h"

#include <vector>

namespace desk {

class Slide {
public:
    // VK was just typed by a finger: Space and Backspace may begin a slide. Any other key ends one.
    void typed(int64_t ns, int vk, const Fingers &f);
    // Every frame. Adds what the slide types to OUT. SHIFT: it's latched (sliding on Space then selects).
    void step(int64_t ns, const Fingers &f, bool shift, std::vector<Key> &out);
    // While sliding, the keys the model names under the sliding finger go: takes them out of KEYS from FIRST on. Any
    // other key ends the slide.
    void filter(int64_t ns, const Fingers &f, std::vector<Key> &keys, size_t first);
    void clear() { *this = {}; }
    void lowered(float by_mm) { at_.z -= by_mm, from_.z -= by_mm, deep_ -= by_mm; }
    int sliding() const { return on_ ? vk_ : 0; }

private:
    void highlight(int words, bool shift, std::vector<Key> &out);
    int vk_ = 0, tip_ = 0;     // 0: none
    bool on_ = false;          // it has slid far enough
    bool moved_cursor_ = false;
    Vec3 at_, from_;           // where it pressed; where the slide began (follows a slow drift until it's on)
    float deep_ = -1e9f, x_ = 0, part_ = 0;
    int words_ = 0, far_ = 0, lifted_ = 0;
    int64_t last_ = 0, moved_ = 0;
};

}  // namespace desk
