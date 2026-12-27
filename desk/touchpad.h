// The touchpad's gestures, from how each finger touches and moves (touchreader.h): slide a finger to move the pointer,
// tap to click, tap and slide to drag, tap with two fingers to right-click (three: middle-click), slide two to scroll.
// After UmeFrame's (MIT, github.com/Minty245/UmeFrame, surface_touchpad.cpp).
#pragma once

#include "touchreader.h"

#include <cstdint>
#include <string>
#include <vector>

namespace desk {

struct TouchpadSettings {
    float gain = 12;              // pointer pixels for each mm of finger travel (slow motion counts for less)
    float scroll_mm = 4.5f;       // two-finger travel for a wheel step
    bool natural_scroll = false;  // the page follows the fingers
};

class Touchpad {
public:
    void configure(const TouchpadSettings &s) { s_ = s; }
    void step(int64_t ns, const TouchReader::Touch &t);   // one frame with the hand on the pad
    void end();      // the hand left it, or types: let go without a click
    // What to send since the last call. NS: now, for the glide after a flick.
    struct Mouse {
        int dx = 0, dy = 0;    // pixels, y down
        int wheel = 0;         // 120ths of a step, up positive
        int right_clicks = 0, middle_clicks = 0;
        std::string left;      // the left button in order: 'd' down, 'u' up
        bool any() const { return dx || dy || wheel || !left.empty() || right_clicks || middle_clicks; }
    };
    Mouse take(int64_t ns);
    int fingers() const { return touching_[1] + touching_[2]; }   // index and middle on the desk
    bool gliding() const { return glide_ != Glide::None; }

private:
    void button(bool down);
    void one_finger(int64_t ns, int64_t before, float dt, const TouchReader::Touch &t);
    void two_fingers(int64_t ns, int64_t before, float dt, const TouchReader::Touch &t);
    Vec3 smooth(Vec3 mm, float dt);
    float steps(Vec3 mm, float speed) const;
    Vec3 undo_lift(int64_t ns) const;
    void flick(bool scroll, int64_t since);

    TouchpadSettings s_;
    enum class G { Idle, One, Two, Lifting } g_ = G::Idle;
    enum class Glide { None, Pointer, Scroll } glide_ = Glide::None;
    std::array<bool, TouchReader::kTouchDigits> touching_{};
    int64_t last_ = 0, start_ = 0, up_at_ = 0, one_since_ = 0, glide_ns_ = 0;
    int finger_ = 1;              // the one that points: the index finger, or the middle one on its own
    float travel_ = 0;
    Vec3 held_, net_, sent_;      // this touch's motion (mm): held back until it's no tap, all of it, what the pointer got
    struct Step {
        int64_t ns;
        float speed;
        Vec3 sent;
    };
    std::vector<Step> steps_;
    Vec3 smooth_v_, glide_v_;
    std::array<Vec3, 3> recent_{};   // the finger's velocity on the last three frames, newest first
    bool moving_ = false, tap_ = false, down_ = false, stopper_ = false;
    int frames_two_ = 0, frames_three_ = 0;
    float acc_x_ = 0, acc_y_ = 0, acc_wheel_ = 0;
    Mouse out_;
};

}  // namespace desk
