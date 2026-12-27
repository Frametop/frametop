// Which fingers touch the desk beside the keys, and how they move: Meta's surface touchpad model (STPV32_Day0, from the
// wearer's own Quest 3 firmware) on one hand's points and image features. The input follows Meta's tracker as UmeFrame
// worked it out (MIT, github.com/Minty245/UmeFrame, surface_touchpad.cpp).
#pragma once

#include "board.h"
#include "layout.h"
#include "vec.h"

#include <array>
#include <functional>
#include <vector>

namespace desk {

class TouchReader {
public:
    static constexpr int kTouchDigits = 4, kInput = 193;   // thumb, index, middle, ring
    struct State {
        std::vector<float> last_tip = std::vector<float>(kTouchDigits * 3), last_wrist = std::vector<float>(3),
                           k = std::vector<float>(6 * 31 * 128), v = k, conv = std::vector<float>(6 * 128 * 15);
    };
    // in: the 193 values; out: [4][5], for each digit the chance that it touches and its velocity x, y (mm/s)
    using Model = std::function<bool(const float *in, float *out, State &st)>;
    void set_model(Model m) { model_ = std::move(m); }
    struct Touch {
        std::array<float, kTouchDigits> chance{};
        std::array<std::array<float, 2>, kTouchDigits> speed{};   // mm/s: x right, y away from you
    };
    // One frame of the touchpad's hand; false when it's too far from the pad (its next frame starts the model afresh).
    bool step(const Hand &h, bool right, const Board &b, const Area &pad, Touch &out);
    void reset();
    static void features(const Hand &h, bool right, const Board &b, const Area &pad, float out[kInput]);

private:
    Model model_;
    State st_;
    bool fresh_ = true;
};

// Whether this hand's index or middle fingertip is over the pad. WAS: it was in the last frame (a little slack).
bool over_pad(const Board &b, const Area &pad, const HandPoints &p, bool was);

}  // namespace desk
