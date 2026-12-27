// Which key was typed: Meta's surface keyboard model (SKBV32_Day0, from the wearer's own Quest 3 firmware) reads both
// hands' fingertips and image features every frame and names keys. The features and the decoder follow Meta's tracker
// as UmeFrame worked them out (MIT, github.com/Minty245/UmeFrame, surface_keyboard.cpp).
#pragma once

#include "board.h"
#include "keys.h"
#include "vec.h"

#include <functional>
#include <vector>

namespace desk {

class KeyReader {
public:
    static constexpr int kPerHand = 62, kSymbols = 57, kModifiers = 2, kContext = 80;
    static constexpr int kOutputs = kSymbols + 2 * kModifiers;
    static const std::array<int, kSymbols> &alphabet();   // 0: none, then key codes

    // What the model remembers: the attention's last kContext frames (ring buffers: [layer 5][hand 2][head 8][frame][48],
    // NEXT is the oldest frame) and its convolutions' last few.
    struct State {
        std::vector<float> k = std::vector<float>(5 * kContext * 2 * 384), v = k, conv = std::vector<float>(5 * 2 * 384 * 6);
        int next = 0;
    };
    // features [2][62], latents [2][128] -> out: 57 key logits, then Shift's and Alt's (off, on)
    using Model = std::function<bool(const float *features, const float *latents, float *out, State &st)>;
    void set_model(Model m) { model_ = std::move(m); }

    // One frame. HANDS[k].seen: it types (one on the touchpad doesn't). HEAD_BACK: the head's +z axis in the room.
    // Adds what was typed to OUT: Tap for a key, Down and Up for Shift.
    void step(int64_t ns, const Hand hands[2], const Board &b, Vec3 head_back, std::vector<Key> &out);
    // The keyboard moved or the hands are gone: the model starts afresh, and a latched Shift comes up.
    void reset(std::vector<Key> &out);
    void placed() { have_pitch_ = false; }   // the head's pitch counts from the next frame
    bool shift() const { return shift_; }
    bool hand_counts(int k) const { return counts_[k]; }

    // The model's 62 values for one hand; false (all zeros) when it's not on the keyboard.
    static bool features(const Board &b, const Hand &h, bool right, float tilt, float out[kPerHand]);
    void decode(const float out[kOutputs], std::vector<Key> &keys);

private:
    Model model_;
    State st_;
    bool fresh_ = true, shift_ = false, have_pitch_ = false, counts_[2]{};
    float pitch0_ = 0;
    int symbol_ = 0;
    int64_t active_ = 0;
};

}  // namespace desk
