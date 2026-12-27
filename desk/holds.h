// Keys that stay down while their finger does, so they repeat as on a real keyboard: Backspace, Enter and the arrows.
#pragma once

#include "fingers.h"
#include "keys.h"

#include <vector>

namespace desk {

class Holds {
public:
    // A key was typed (a Tap): it goes to OUT, as a Down when its finger is still on it. Any key held before comes up.
    void typed(int64_t ns, const Key &k, const Fingers &f, std::vector<Key> &out);
    void step(int64_t ns, const Fingers &f, std::vector<Key> &out);   // lets go of keys whose finger lifted or slid off
    void release(std::vector<Key> &out);
    void lowered(float by_mm) { at_.z -= by_mm; }
    int held() const { return vk_; }

private:
    int vk_ = 0, tip_ = 0, off_ = 0;
    Vec3 at_;
};

// Shift tapped twice quickly: Caps Lock, which the model doesn't type.
class CapsTap {
public:
    // The keys typed this frame from FIRST on: a second quick Shift tap adds Caps after it, and the A or Z the model
    // names beside a tapped Shift goes.
    void step(int64_t ns, const Fingers &f, bool shift, std::vector<Key> &keys, size_t first);

private:
    int64_t shift_at_ = 0;
    int taps_ = 0;
};

}  // namespace desk
