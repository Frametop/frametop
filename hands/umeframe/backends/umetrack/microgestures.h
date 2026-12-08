// Meta's microgesture model (MGV32, Lumince's ONNX export mg_v32.onnx; private: Meta's weights). Small thumb
// movements against the index finger: swipes along it, a thumb tap, index / middle pinch start and end.
// Needs Meta's tracking model V32: per hand and frame, its 12 first joint angles and 128 image features
// (mv_img_features) go into a 165-frame history; the model reads the whole history each frame.
#pragma once
#include <array>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "backends/ort_session.h"

namespace fht {

class MicroGestures {
public:
    static constexpr int kFrames = 165, kAngles = 12, kFeatures = 128, kGestures = 10;
    // Our own events on top of the model's (it has no "held"): a swipe whose thumb then stays still is held until
    // the thumb moves again; the swipe back that follows (the thumb returning) is swallowed.
    static constexpr int kSwipeHeld = 11, kSwipeLetGo = 12;
    // Model order (gesture_probs): 0 is "no gesture".
    static const char* name(int g);

    bool load(const std::string& path, std::string& error);
    bool loaded() const { return loaded_; }
    bool active() const { return loaded_; }
    void set_threshold(float on) { on_ = on; }
    // A thumb tap only counts if it beats every other output, "no gesture" included, by this much. The start of a
    // swipe often reads as a weak tap (Minty's recording: 0.58 vs 0.40 "no gesture"); real taps won by 0.58 or more.
    // Meta's gating has a similar minRawCandidateMargin (value unknown).
    void set_tap_margin(float m) { tap_margin_ = m; }
    // Meta's candidate gating (Meta's names, our values): a tap only counts if,
    // within the last `lookback_ms`, the thumb tip came within `thumb_mm` of the index finger (0 = off) and the hand
    // pose was never unsure. The model reports a gesture once it's over, hence the look back.
    void set_gating(float thumb_mm, int lookback_ms) {
        gate_thumb_mm_ = thumb_mm;
        gate_lookback_ms_ = lookback_ms;
    }
    // Per frame, before run(): the thumb tip's distance to the index finger (mm) for a hand that was pushed, or
    // unsure() for a tracked hand whose pose wasn't sure enough to push.
    void support(int side, float thumb_mm);
    void unsure(int side, int64_t ts);
    float thumb_mm(int side) const { return hands_[side ? 1 : 0].thumb_mm; }  // closest in the look back window
    // Held swipes: thumb joint-angle speed (rad/s, summed over its 4 angles) under `still` for `still_ms` within
    // `window_ms` of the swipe = held; over `move` = let go. Tuned on Minty's recording (tools: replay of mg.bin): all
    // 4 held swipes held with their returns swallowed, none of the 7 quick swipes held.
    void set_hold(bool on, float still = 1.0f, float move = 2.5f, int still_ms = 700, int window_ms = 1200) {
        hold_on_ = on;
        hold_still_ = still;
        hold_move_ = move;
        hold_still_ms_ = still_ms;
        hold_window_ms_ = window_ms;
    }
    // Optional: append every frame (time, side, inputs, outputs) to this file, for checking offline.
    bool record_to(const std::string& path);

    // One tracked frame of one hand (side 0 = left, 1 = right). Call run() once per frame after pushing both.
    void push(int side, int64_t ts, const float* angles20, const float* features128);
    void lost(int side);  // hand gone: forget its history (Meta: a lost hand ends every gesture)
    void run();

    struct Event {
        int side, gesture;
        float prob;
    };
    std::vector<Event> events;  // from the last run(): gestures that just started
    struct Rejected {
        int side, gesture;
        float prob, thumb_mm;  // closest the thumb came in the look back window
        bool unsure;
    };
    std::vector<Rejected> rejected;  // from the last run(): taps the gating dropped
    std::array<std::array<float, kGestures>, 2> probs{};
    std::array<float, 2> state{};
    double last_ms = 0, total_ms = 0;
    int runs = 0;
    std::array<int, kGestures> counts{};  // events since the last report, all hands
    double gap_ms_avg = 0;                // average time between a hand's frames (the model expects Quest's rate)

private:
    struct Hand {
        std::vector<float> ja = std::vector<float>(kAngles * kFrames), mv = std::vector<float>(kFeatures * kFrames);
        int filled = 0;  // frames seen since the hand appeared
        bool fresh = false;
        int64_t ts = 0, last_ts = 0;
        int active = -1;  // gesture currently held above the threshold
        float last_ja[kAngles] = {}, last_mv[kFeatures] = {};
        float thumb_speed = 0;  // smoothed, rad/s
        int64_t speed_ts = 0;
        // Held swipes
        int swipe = 0;  // last swipe (1-4), 0 = none
        int64_t swipe_ts = 0, still_since = 0, ignore_until = 0;
        int ignore_g = 0;
        bool holding = false;
        // Gating
        int64_t near_ts = 0, unsure_ts = 0;
        float thumb_mm = 1e9f;
        std::vector<std::pair<int64_t, float>> thumb_hist;  // (ts, mm) within the look back window
    };
    void shift_in(Hand& h, const float* ja, const float* mv);
    OrtSession net_;
    bool loaded_ = false;
    void decide(int s, int best_event, float prob);
    float on_ = 0.5f, off_ = 0.3f, tap_margin_ = 0.4f;
    float gate_thumb_mm_ = 30;
    int gate_lookback_ms_ = 300;
    bool hold_on_ = true;
    float hold_still_ = 1.0f, hold_move_ = 2.5f;
    int hold_still_ms_ = 700, hold_window_ms_ = 1200;
    void hold_events(int side, Hand& h, int event, float p);
    Hand hands_[2];
    FILE* rec_ = nullptr;
};

}  // namespace fht
