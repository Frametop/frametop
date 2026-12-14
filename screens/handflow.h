// The drawn hand's fingers between tracking frames (ft-handview, through handhold).
//
// handcut::Hands moves each frame's hand ahead along its palm's velocity, so a palm moves on every
// display frame. The fingers and a turning wrist only change when a frame comes: 60 times a second
// on a display that runs at 90 or more, so they step. Flow carries each joint on about the palm at the
// rate it moved between the last two frames taken, for as long as the newest one has been in hand
// (the time since it was taken less its usual age then, so each display tick moves it on evenly
// whenever the frame was read), up to maxLeadMs. That's 0-17 ms past the newest frame at 60 Hz, where
// fh_predict's finger and wrist prediction (hands/include/fh_predict.h, off) looked 20-60 ms ahead and
// found a finger had often turned back by then. A slow joint's rate is taken for tracking noise and
// fades out, so a still hand doesn't shimmer. handhold fades the jump each new frame makes from what
// was drawn, so a finger that turned back is drawn turning back within a tick or two.
//
// Fable's prototype for the 2026-12-13 report (user: the drawn hands "run at a lower framerate than the
// actual tracking frames"); screens/tools/hand-smoothness.cpp scores it on a recording.
#pragma once

#include "handcut.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace handflow {

struct Params {
    double minLeadMs = -8, maxLeadMs = 25;   // how far before and past the newest frame a joint is carried
    double stillMps = 0.03;                  // a joint's rate about the palm under this is noise; in full at twice it
    double minGapS = 0.005, maxGapS = 0.05;  // two frames further apart than this give no rate
    double ageFollow = 0.05;                 // how fast the usual age of a frame when it's taken is followed
};

class Flow {
public:
    // A frame taken at NOW_NS. CONTINUES: the same hand moving on from the frame before (not one first
    // seen, back after a loss, or a jump taken), so the two give each joint its rate.
    void Take(const handcut::Hand &h, int64_t nowNs, bool continues, const Params &k) {
        float rel[21][3];
        Relative(h, rel);
        const double dt = (h.captureNs - captureNs_) / 1e9;
        const bool rates = continues && have_ && h.id == id_ && dt > k.minGapS && dt < k.maxGapS;
        for (int j = 0; j < 21; ++j)
            for (int i = 0; i < 3; ++i) rate_[j][i] = rates ? float((rel[j][i] - rel_[j][i]) / dt) : 0.0f;
        const double age = (nowNs - h.captureNs) / 1e9;
        ageS_ = rates ? ageS_ + (age - ageS_) * k.ageFollow : age;
        std::copy(&rel[0][0], &rel[0][0] + 21 * 3, &rel_[0][0]);
        captureNs_ = h.captureNs, id_ = h.id, have_ = true;
    }
    void Reset() { *this = Flow{}; }

    // H (the newest frame taken, its palm as handcut::Hands moved it) with each joint carried on about the
    // palm to NOW_NS.
    handcut::Hand At(const handcut::Hand &h, int64_t nowNs, const Params &k) const {
        handcut::Hand o = h;
        const double e = Lead(nowNs, k);
        if (e == 0) return o;
        for (int j = 0; j < 21; ++j) {
            const double g = Gain(j, k);
            for (int i = 0; i < 3; ++i) o.p[j][i] += float(g * rate_[j][i] * e);
        }
        return o;
    }

    // Whether the joints are still being carried on at NOW_NS (half a millimetre a display frame or
    // more): the hand is to be drawn again even with its palm still.
    bool Moving(int64_t nowNs, const Params &k) const {
        const double e = (nowNs - captureNs_) / 1e9 - ageS_;
        if (!have_ || e >= k.maxLeadMs / 1e3) return false;
        for (int j = 0; j < 21; ++j)
            if (Gain(j, k) * Speed(j) >= 0.045) return true;   // 0.5 mm in 11 ms
        return false;
    }

private:
    // the joints less the palm's centre (handcut's prediction moves them all alike)
    static void Relative(const handcut::Hand &h, float out[21][3]) {
        double palm[3];
        h.Palm(palm);
        for (int j = 0; j < 21; ++j)
            for (int i = 0; i < 3; ++i) out[j][i] = float(h.p[j][i] - palm[i]);
    }
    double Lead(int64_t nowNs, const Params &k) const {
        if (!have_) return 0;
        return std::clamp((nowNs - captureNs_) / 1e9 - ageS_, k.minLeadMs / 1e3, k.maxLeadMs / 1e3);
    }
    double Speed(int j) const {
        return std::sqrt(double(rate_[j][0]) * rate_[j][0] + double(rate_[j][1]) * rate_[j][1] + double(rate_[j][2]) * rate_[j][2]);
    }
    double Gain(int j, const Params &k) const {
        return k.stillMps > 0 ? std::clamp((Speed(j) - k.stillMps) / k.stillMps, 0.0, 1.0) : 1.0;
    }

    float rel_[21][3] = {}, rate_[21][3] = {};
    int64_t captureNs_ = 0;
    uint32_t id_ = 0;
    double ageS_ = 0;
    bool have_ = false;
};

}  // namespace handflow
