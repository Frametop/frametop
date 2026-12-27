// The keyboard's place on the desk, how both hands resting flat set it, and how it keeps to the desk's height.
// The geometry follows Meta's tracker as UmeFrame decoded it (MIT, github.com/Minty245/UmeFrame, surface_keyboard.cpp).
#pragma once

#include "vec.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace desk {

// In the room (metres, +y up): the origin is between the G and H keys at the height of a resting fingertip; x right,
// y towards you, z down into the desk.
struct Board {
    bool valid = false;
    Vec3 origin, x{1, 0, 0}, y{0, 0, 1}, z{0, -1, 0};
    Vec3 mm(Vec3 room) const {
        const Vec3 d = room - origin;
        return {dot(d, x) * 1000, dot(d, y) * 1000, dot(d, z) * 1000};
    }
    Vec3 room(Vec3 at_mm) const { return origin + (x * at_mm.x + y * at_mm.y + z * at_mm.z) * 0.001f; }
    void lower(float by_mm) { origin = origin + z * (by_mm * 0.001f); }
    // Level, at ORIGIN, its x axis along ALONG (what of it is level).
    static Board level(Vec3 origin, Vec3 along);
    // Under two resting hands ([0] left, [1] right): the keys' line follows the little fingertips, the height and
    // the middle the index fingertips, and the space bar the thumbs.
    static Board under(const Vec3 index[2], const Vec3 thumb[2], const Vec3 little[2]);
};

// A hand's four fingertips' mean height (mm above the room's floor).
float tips_height(const HandPoints &p);

// Both hands resting flat on the desk, side by side, for half a second: where the keyboard goes.
class FlatHands {
public:
    struct Limits {
        float rest_s = 0.5f;
        float tips_mm = 25;      // the four fingertips within this of one height
        float palm_deg = 35;     // the back of the hand within this of facing up
        float thumbs_mm = 150;   // the thumbs this near each other: on thighs they aren't
        float still_mm = 15;     // the wrists stay within this of where the rest began
        float settle_mm = 6;     // ...and the fingertips' height within this
    };
    // Every frame; true once a rest is long enough, with the keyboard in out. The hands must lift before the next.
    bool step(int64_t ns, const Hand hands[2], Board &out);
    void reset() { since_ = 0, used_ = false; }
    float progress(int64_t ns) const;   // 0..1 of the rest
    const char *missing() const { return missing_; }   // what isn't right yet, "" when they rest

private:
    Limits lim_;
    int64_t since_ = 0;
    bool used_ = false;
    int frames_ = 0;
    Vec3 wrist_[2], index_[2], thumb_[2], little_[2];
    float height_[2]{};
    const char *missing_ = "both hands";
};

// Keeps the keyboard at the desk's height: where fingertips press, and that they can't go through the desk.
class DeskHeight {
public:
    // A fingertip pressed a key or the touchpad DOWN mm below the keyboard; the correction (mm down), mostly 0.
    float pressed(float down);
    // One hand's points on the board this frame; the correction for fingertips that keep going well below it.
    float watch(int64_t ns, int hand, const Board &b, const HandPoints &p);
    void moved(float down);   // the keyboard was lowered by this much
    void reset();

private:
    bool knows() const { return presses_.size() >= 8; }
    std::vector<float> presses_;
    int wait_ = 0;
    std::vector<std::pair<int64_t, float>> deep_[2];
};

}  // namespace desk
