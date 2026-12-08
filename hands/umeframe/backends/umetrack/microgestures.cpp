#include "backends/umetrack/microgestures.h"

#include <algorithm>
#include <cmath>
#include <chrono>
#include <cstring>

namespace fht {

const char* MicroGestures::name(int g) {
    static const char* n[kGestures] = {"no gesture",  "swipe to the tip", "swipe to the knuckle", "swipe forward",
                                       "swipe back",  "thumb tap",        "pinch start",          "pinch end",
                                       "middle pinch start", "middle pinch end"};
    if (g == kSwipeHeld) return "swipe held";
    if (g == kSwipeLetGo) return "swipe let go";
    return g >= 0 && g < kGestures ? n[g] : "?";
}

bool MicroGestures::load(const std::string& path, std::string& error) {
    loaded_ = net_.load(path, 1, error);
    return loaded_;
}

bool MicroGestures::record_to(const std::string& path) {
    rec_ = std::fopen(path.c_str(), "ab");
    return rec_ != nullptr;
}

// History is stored channel-major ([channel][frame], oldest frame first), as the model reads it.
void MicroGestures::shift_in(Hand& h, const float* ja, const float* mv) {
    auto push = [](std::vector<float>& buf, int channels, const float* v) {
        for (int c = 0; c < channels; ++c) {
            float* row = buf.data() + static_cast<size_t>(c) * kFrames;
            std::memmove(row, row + 1, (kFrames - 1) * sizeof(float));
            row[kFrames - 1] = v[c];
        }
    };
    if (h.filled == 0) {
        // A new hand: fill the history with this frame (a still hand), so the model can run from the start.
        for (int c = 0; c < kAngles; ++c) std::fill_n(h.ja.data() + static_cast<size_t>(c) * kFrames, kFrames, ja[c]);
        for (int c = 0; c < kFeatures; ++c) std::fill_n(h.mv.data() + static_cast<size_t>(c) * kFrames, kFrames, mv[c]);
    } else {
        push(h.ja, kAngles, ja);
        push(h.mv, kFeatures, mv);
    }
    ++h.filled;
}

void MicroGestures::push(int side, int64_t ts, const float* angles20, const float* features128) {
    Hand& h = hands_[side ? 1 : 0];
    if (h.filled > 0 && ts > h.speed_ts) {
        float d = 0;
        for (int c = 0; c < 4; ++c) d += std::fabs(angles20[c] - h.last_ja[c]);
        float sp = d / static_cast<float>((ts - h.speed_ts) * 1e-9);
        h.thumb_speed = 0.5f * h.thumb_speed + 0.5f * sp;
    }
    h.speed_ts = ts;
    shift_in(h, angles20, features128);  // the model takes the first 12 of the 20 angles
    std::copy_n(angles20, kAngles, h.last_ja);
    std::copy_n(features128, kFeatures, h.last_mv);
    h.fresh = true;
    if (h.last_ts && ts > h.last_ts) {
        double gap = (ts - h.last_ts) * 1e-6;
        if (gap < 200) gap_ms_avg = gap_ms_avg ? 0.98 * gap_ms_avg + 0.02 * gap : gap;
    }
    h.last_ts = h.ts = ts;
}

void MicroGestures::lost(int side) {
    Hand& h = hands_[side ? 1 : 0];
    h.filled = 0;
    h.fresh = false;
    h.last_ts = 0;
    h.active = -1;
    h.thumb_speed = 0;
    h.speed_ts = 0;
    h.swipe = 0;
    h.holding = false;
    h.ignore_until = 0;
    h.thumb_hist.clear();
    h.thumb_mm = 1e9f;
    probs[side ? 1 : 0] = {};
}

void MicroGestures::support(int side, float thumb_mm) {
    Hand& h = hands_[side ? 1 : 0];
    h.thumb_hist.push_back({h.ts, thumb_mm});
    while (!h.thumb_hist.empty() && h.ts - h.thumb_hist.front().first > int64_t(gate_lookback_ms_) * 1000000)
        h.thumb_hist.erase(h.thumb_hist.begin());
    h.thumb_mm = 1e9f;
    for (const auto& e : h.thumb_hist) h.thumb_mm = std::min(h.thumb_mm, e.second);
}

void MicroGestures::unsure(int side, int64_t ts) { hands_[side ? 1 : 0].unsure_ts = ts; }

void MicroGestures::run() {
    events.clear();
    rejected.clear();
    if (!loaded_) return;
    int sides[2], n = 0;
    for (int s = 0; s < 2; ++s)
        if (hands_[s].fresh) sides[n++] = s;
    if (!n) return;
    Tensor mv{"mv_fea", {n, kFeatures, kFrames}, {}}, ja{"ja_fea", {n, kAngles, kFrames}, {}};
    for (int i = 0; i < n; ++i) {
        const Hand& h = hands_[sides[i]];
        mv.data.insert(mv.data.end(), h.mv.begin(), h.mv.end());
        ja.data.insert(ja.data.end(), h.ja.begin(), h.ja.end());
    }
    Tensor gp{"gesture_probs", {}, {}}, st{"state", {}, {}};
    std::vector<Tensor*> ins = {&mv, &ja}, outs = {&gp, &st};
    std::string err;
    auto t0 = std::chrono::steady_clock::now();
    bool ok = net_.run(ins, outs, err);
    last_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    total_ms += last_ms;
    ++runs;
    if (!ok || gp.data.size() < static_cast<size_t>(n * kGestures)) {
        std::fprintf(stderr, "fht-trackerd: microgestures: %s\n", err.c_str());
        return;
    }
    for (int i = 0; i < n; ++i) {
        int s = sides[i];
        Hand& h = hands_[s];
        h.fresh = false;
        std::copy_n(gp.data.begin() + i * kGestures, kGestures, probs[s].begin());
        state[s] = st.data.size() > static_cast<size_t>(i) ? st.data[i] : 0;
        if (rec_) {  // one record: time, side, this frame's 12 angles + 128 features, 10 probabilities, state
            int64_t t = h.ts;
            int32_t sd = s;
            float last[kAngles + kFeatures];
            for (int c = 0; c < kAngles; ++c) last[c] = h.ja[static_cast<size_t>(c) * kFrames + kFrames - 1];
            for (int c = 0; c < kFeatures; ++c) last[kAngles + c] = h.mv[static_cast<size_t>(c) * kFrames + kFrames - 1];
            std::fwrite(&t, sizeof(t), 1, rec_);
            std::fwrite(&sd, sizeof(sd), 1, rec_);
            std::fwrite(last, sizeof(float), kAngles + kFeatures, rec_);
            std::fwrite(probs[s].data(), sizeof(float), kGestures, rec_);
            std::fwrite(&state[s], sizeof(float), 1, rec_);
        }
        // An event when a gesture becomes the clear top answer; it can fire again once it falls back below off_.
        if (h.active >= 0 && probs[s][h.active] < off_) h.active = -1;
        int best = 1;
        for (int g = 2; g < kGestures; ++g)
            if (probs[s][g] > probs[s][best]) best = g;
        int event = 0;
        float second = 0;
        for (int g = 0; g < kGestures; ++g)
            if (g != best) second = std::max(second, probs[s][g]);
        bool weak_tap = best == 5 && probs[s][best] - second < tap_margin_;
        if (h.active < 0 && probs[s][best] > on_ && !weak_tap) {
            h.active = best;  // stays set even if decide() drops it, so the same peak doesn't fire next frame
            event = best;
        }
        decide(s, event, event ? probs[s][event] : 0.0f);
    }
    if (rec_) std::fflush(rec_);
}

// Gating (taps only), then holds, for an event from the model.
void MicroGestures::decide(int s, int event, float prob) {
    Hand& h = hands_[s];
    // Taps only: a dropped swipe lost the scroll and also hid it from the "no tap right after a swipe" rule,
    // so the tap at its start got through (Minty, 2026-11-23: more taps than scrolls).
    if (event == 5) {
        bool unsure = h.unsure_ts && h.ts - h.unsure_ts <= int64_t(gate_lookback_ms_) * 1000000;
        bool far = gate_thumb_mm_ > 0 && h.thumb_mm > gate_thumb_mm_;
        if (unsure || far) {
            rejected.push_back({s, event, prob, h.thumb_mm, unsure});
            event = 0;
        }
    }
    if (hold_on_) {
        hold_events(s, h, event, prob);
    } else if (event) {
        events.push_back({s, event, prob});
    }
    for (const auto& e : events)
        if (e.side == s && e.gesture < kGestures && e.gesture == event) ++counts[event];
}

void MicroGestures::hold_events(int side, Hand& h, int event, float p) {
    auto opposite = [](int g) { return g == 1 ? 2 : g == 2 ? 1 : g == 3 ? 4 : g == 4 ? 3 : 0; };
    const int64_t ms = 1000000;
    bool swipe = event >= 1 && event <= 4;
    if (swipe && h.holding && event == opposite(h.swipe)) {  // the thumb came back before it read as moving
        h.holding = false;
        h.swipe = 0;
        events.push_back({side, kSwipeLetGo, p});
        return;
    }
    if (swipe && event == h.ignore_g && h.ts < h.ignore_until) {  // the return after a held swipe: swallow it
        h.ignore_until = 0;
        return;
    }
    if (event == 5 && h.holding) return;  // a tap while scrolling: ignore it (it used to end the scroll and click)
    if (event) {
        if (h.holding) {  // anything else ends a hold first
            h.holding = false;
            events.push_back({side, kSwipeLetGo, 0});
        }
        events.push_back({side, event, p});
        h.swipe = swipe ? event : 0;
        h.swipe_ts = h.ts;
        h.still_since = 0;
        return;
    }
    if (h.swipe && !h.holding) {
        if (h.ts - h.swipe_ts > hold_window_ms_ * ms) {
            h.swipe = 0;  // a normal, quick swipe
        } else if (h.thumb_speed < hold_still_) {
            if (!h.still_since) h.still_since = h.ts;
            if (h.ts - h.still_since >= hold_still_ms_ * ms) {
                h.holding = true;
                events.push_back({side, kSwipeHeld, 0});
            }
        } else {
            h.still_since = 0;
        }
    } else if (h.holding && (h.thumb_speed > hold_move_ || h.ts - h.swipe_ts > 10000 * ms)) {
        h.holding = false;
        h.ignore_g = opposite(h.swipe);
        h.ignore_until = h.ts + 800 * ms;
        h.swipe = 0;
        events.push_back({side, kSwipeLetGo, 0});
    }
}

}  // namespace fht
