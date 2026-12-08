// The drawn hands between, across and past ft-hands' frames (ft-handview). The tracking comes about
// 30 times a second, so a hand drawn as each frame comes steps along; and when the tracking loses a
// hand, or misreads one for a frame, the drawn hand vanished or jumped about. User, 2026-10-13:
// "implement interpolation for the rendered hands so that they feel smoother", and "if the hand is
// lost it's preferable the rendered hand display freeze instead of make impossible movements, spaz
// out, or vanish until a few seconds have passed". Per side, so:
// - Interpolation: a new frame blends in from the pose drawn now over about the time since the frame
//   before (Params::blendMinMs to blendMaxMs), joint by joint, and is drawn in between.
// - Freezing: a hand that stops being tracked stays where it was last drawn for holdS, then goes.
// - Impossible movements: a frame whose palm is further from the last one taken than the hand could have
//   moved (jumpM, or jumpSpeed m/s over the time since), or turned over (flipDeg) in one frame, isn't
//   drawn until confirmFrames frames in a row agree with each other by the same test (or confirmMaxS
//   passes); the drawn hand holds still meanwhile, then goes straight there. So does a hand coming back
//   after a loss, and one first seen.
#pragma once

#include "handcut.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>

namespace handhold {

struct Params {
    double holdS = 3.0;           // a lost hand stays, frozen, this long
    double blendMinMs = 15, blendMaxMs = 70;
    // the palm's farthest plausible move: jumpM, or jumpSpeed m/s (the lazy susan's strokes peak at 4.5)
    double jumpM = 0.15, jumpSpeed = 6.0;
    double flipDeg = 100;         // the palm turning more than this within 0.2 s is a misreading too
    int confirmFrames = 2;
    double confirmMaxS = 0.25;    // frames that never agree are taken after this
    double snapM = 0.05;          // a confirmed jump or a return further than this goes straight there
};

inline void Normal(const handcut::Hand &h, double n[3]) {   // the palm's normal (its sign per side)
    double a[3], b[3];
    for (int i = 0; i < 3; ++i) a[i] = h.p[5][i] - h.p[0][i], b[i] = h.p[17][i] - h.p[0][i];
    n[0] = a[1] * b[2] - a[2] * b[1], n[1] = a[2] * b[0] - a[0] * b[2], n[2] = a[0] * b[1] - a[1] * b[0];
    const double l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]) + 1e-12;
    for (int i = 0; i < 3; ++i) n[i] /= l;
}

inline double PalmDistance(const handcut::Hand &a, const handcut::Hand &b) {
    double pa[3], pb[3];
    a.Palm(pa), b.Palm(pb);
    return std::sqrt((pa[0] - pb[0]) * (pa[0] - pb[0]) + (pa[1] - pb[1]) * (pa[1] - pb[1]) + (pa[2] - pb[2]) * (pa[2] - pb[2]));
}

// Could the hand have gone from a to b in gapS seconds?
inline bool Plausible(const handcut::Hand &a, const handcut::Hand &b, double gapS, const Params &k) {
    if (PalmDistance(a, b) > std::max(k.jumpM, k.jumpSpeed * gapS)) return false;
    if (gapS > 0.2) return true;
    double na[3], nb[3];
    Normal(a, na), Normal(b, nb);
    const double c = na[0] * nb[0] + na[1] * nb[1] + na[2] * nb[2];
    return c >= std::cos(k.flipDeg * M_PI / 180);
}

// a + (b - a) t, joint by joint (the side, the ids and the flags are b's)
inline handcut::Hand Lerp(const handcut::Hand &a, const handcut::Hand &b, double t) {
    handcut::Hand o = b;
    const float u = float(std::clamp(t, 0.0, 1.0));
    auto mix = [u](const float *x, const float *y, float *out, int n) {
        for (int i = 0; i < n; ++i) out[i] = x[i] + (y[i] - x[i]) * u;
    };
    for (int j = 0; j < 21; ++j) mix(a.p[j], b.p[j], o.p[j], 3);
    mix(a.radius, b.radius, o.radius, 21);
    mix(a.bone, b.bone, o.bone, 20);
    mix(a.elbow, b.elbow, o.elbow, 3);
    mix(a.pinchPoint, b.pinchPoint, o.pinchPoint, 3);
    mix(a.contact, b.contact, o.contact, 3);
    return o;
}

class Side {
public:
    // Once per tick: the tracked hand now (null: not tracked), the hands frame counter (handcut::Hands
    // ::frame()), now (CLOCK_MONOTONIC ns). The pose to draw, or null: nothing to draw.
    const handcut::Hand *Update(const handcut::Hand *hand, uint64_t frame, int64_t nowNs, const Params &k) {
        const bool newFrame = frame != frame_;
        frame_ = frame;
        if (!hand) {
            pending_ = 0;
            if (!have_) return nullptr;
            if (!lostNs_) lostNs_ = nowNs, ++holds;
            if (nowNs - lostNs_ > int64_t(k.holdS * 1e9)) return have_ = false, nullptr;
            return &shown_;
        }
        if (!have_) {   // first seen, or back after the hold: no pose to blend from
            if (!Confirmed(*hand, newFrame, nowNs, k)) return nullptr;
            Accept(*hand, nowNs, true, k);
        } else if (newFrame) {
            const bool back = lostNs_ != 0;
            if (!back && Plausible(last_, *hand, (nowNs - acceptNs_) / 1e9, k)) {
                Accept(*hand, nowNs, false, k);   // (a misread frame before it is let go)
            } else {
                if (!back && !pending_) ++jumps;
                if (!Confirmed(*hand, true, nowNs, k)) return &shown_;   // held still meanwhile
                Accept(*hand, nowNs, PalmDistance(shown_, *hand) > k.snapM, k);
            }
        } else if (pending_) {
            return &shown_;
        }
        const double t = blendMs_ > 0 ? (nowNs - blendNs_) / 1e6 / blendMs_ : 1;
        shown_ = t >= 1 ? *hand : Lerp(from_, *hand, t);
        return &shown_;
    }
    // Drop the hand now (Room View, a controller in it, no head pose).
    void Reset() { have_ = false, pending_ = 0, lostNs_ = 0; }
    bool frozen() const { return have_ && (lostNs_ != 0 || pending_ > 0); }
    bool blending(int64_t nowNs) const { return have_ && !frozen() && nowNs - blendNs_ < int64_t(blendMs_ * 1e6); }
    int holds = 0, jumps = 0;   // losses held, frames refused as jumps (counters for the status line)

private:
    // Counts frames toward confirming a jump or a return: each must be plausible from the one before.
    // Frames that never settle are taken anyway after confirmMaxS, rather than holding a tracked hand still.
    bool Confirmed(const handcut::Hand &h, bool newFrame, int64_t nowNs, const Params &k) {
        if (!newFrame) return pending_ >= k.confirmFrames;
        if (!pending_) pendingNs_ = nowNs;
        pending_ = pending_ > 0 && Plausible(candidate_, h, (nowNs - candidateNs_) / 1e9, k) ? pending_ + 1 : 1;
        candidate_ = h, candidateNs_ = nowNs;
        return pending_ >= k.confirmFrames || nowNs - pendingNs_ > int64_t(k.confirmMaxS * 1e9);
    }
    void Accept(const handcut::Hand &h, int64_t nowNs, bool snap, const Params &k) {
        from_ = snap ? h : shown_;
        blendMs_ = snap ? 0 : std::clamp((nowNs - acceptNs_) / 1e6, k.blendMinMs, k.blendMaxMs);
        blendNs_ = acceptNs_ = nowNs;
        last_ = h;
        if (snap) shown_ = h;
        have_ = true, pending_ = 0, lostNs_ = 0;
    }
    handcut::Hand shown_{}, from_{}, last_{}, candidate_{};   // drawn, blended from, last taken, waiting
    bool have_ = false;
    uint64_t frame_ = ~uint64_t(0);
    int pending_ = 0;
    int64_t lostNs_ = 0, acceptNs_ = 0, blendNs_ = 0, candidateNs_ = 0, pendingNs_ = 0;
    double blendMs_ = 0;
};

// Like Lerp, but carries joints past b (t > 1) when a camera frame arrives slightly late,
// keeping radii and bone lengths at b's values so fingers do not stretch.
inline handcut::Hand Extrapolate(const handcut::Hand &a, const handcut::Hand &b, double t) {
    handcut::Hand o = b;
    const float u = float(t);
    auto mix = [u](const float *x, const float *y, float *out, int n) {
        for (int i = 0; i < n; ++i) out[i] = x[i] + (y[i] - x[i]) * u;
    };
    for (int j = 0; j < 21; ++j) mix(a.p[j], b.p[j], o.p[j], 3);
    mix(a.elbow, b.elbow, o.elbow, 3);
    mix(a.pinchPoint, b.pinchPoint, o.pinchPoint, 3);
    mix(a.contact, b.contact, o.contact, 3);
    return o;
}

inline void Translate(handcut::Hand &h, const double d[3]) {
    const float dx = float(d[0]), dy = float(d[1]), dz = float(d[2]);
    for (int j = 0; j < 21; ++j) h.p[j][0] += dx, h.p[j][1] += dy, h.p[j][2] += dz;
    h.elbow[0] += dx, h.elbow[1] += dy, h.elbow[2] += dz;
    h.pinchPoint[0] += dx, h.pinchPoint[1] += dy, h.pinchPoint[2] += dz;
    h.contact[0] += dx, h.contact[1] += dy, h.contact[2] += dz;
}

struct ClockParams {
    double holdS = 3.0;           // a lost hand stays frozen this long
    double jumpM = 0.15, jumpSpeed = 6.0;
    double flipDeg = 100;
    int confirmFrames = 2;
    double confirmMaxS = 0.25;
    double snapM = 0.05;
    double extraMs = 25.0;        // bounded extrapolation if a frame arrives late
    double marginMs = 1.5;        // small safety margin past gapMs + lateMs
    double snapEaseMs = 35.0;     // ease-out constant if late extrapolation overshoots
    double leadMs = 15.0;         // damped C0 palm velocity lead (0 = pure interpolation)
    double leadStillMps = 0.05;   // under this speed (m/s), lead is 0
    double leadMaxMps = 3.5;      // cap on velocity used for lead
};

// Clock-aligned display-rate interpolator: keeps recent accepted capture-time poses and samples
// them smoothly along the camera clock at display refresh rate (e.g. 120 Hz), avoiding arrival
// jitter and t=0 redraw stalls while keeping Side's jump rejection and freeze-on-loss guards.
class ClockSide {
public:
    const handcut::Hand *Update(const handcut::Hand *hand, uint64_t frame, int64_t nowNs, const ClockParams &k) {
        const bool newFrame = frame != frame_;
        frame_ = frame;
        if (!hand) {
            pending_ = 0;
            havePrevCand_ = false;
            if (!have_) return nullptr;
            if (!lostNs_) lostNs_ = nowNs, ++holds;
            if (nowNs - lostNs_ > int64_t(k.holdS * 1e9)) {
                Reset();
                return nullptr;
            }
            return &shown_;
        }
        bool needEase = false;
        const handcut::Hand prevShown = shown_;
        if (!have_) {
            if (!Confirmed(*hand, newFrame, nowNs, k)) return nullptr;
            SeedFresh(*hand, nowNs, k);
        } else if (newFrame) {
            const bool back = lostNs_ != 0;
            if (!back && Plausible(last_, *hand, (nowNs - acceptNs_) / 1e9, BaseParams(k))) {
                needEase = wasLate_ && k.snapEaseMs > 0;
                PushSample(*hand, nowNs, k);
            } else {
                if (!back && !pending_) ++jumps;
                if (!Confirmed(*hand, true, nowNs, k)) return &shown_;
                const bool snap = PalmDistance(shown_, *hand) > k.snapM;
                needEase = !snap && k.snapEaseMs > 0;
                SeedFresh(*hand, nowNs, k);
            }
        } else if (pending_) {
            return &shown_;
        }
        const double targetDelay = lateMs_ + gapMs_ + k.marginMs;
        if (delayMs_ <= 0) delayMs_ = targetDelay;
        else delayMs_ += (targetDelay > delayMs_ ? 0.3 : 0.05) * (targetDelay - delayMs_);
        const double showTs = double(nowNs) - (offMinMs_ + delayMs_) * 1e6;
        handcut::Hand base{};
        bool late = false;
        EvalTimeline(showTs, k, base, late);
        if (needEase) {
            auto diff = [](const float *a, const float *b, float *out, int n) {
                for (int i = 0; i < n; ++i) out[i] = std::clamp(a[i] - b[i], -0.05f, 0.05f);
            };
            for (int j = 0; j < 21; ++j) diff(prevShown.p[j], base.p[j], snapP_[j], 3);
            diff(prevShown.elbow, base.elbow, snapElbow_, 3);
            diff(prevShown.pinchPoint, base.pinchPoint, snapPinch_, 3);
            diff(prevShown.contact, base.contact, snapContact_, 3);
            snapNs_ = nowNs;
        }
        ApplySnap(base, nowNs, k);
        shown_ = base;
        wasLate_ = late;
        return &shown_;
    }

    void Reset() {
        have_ = false, pending_ = 0, lostNs_ = 0, havePrevCand_ = false;
        wasLate_ = false, snapNs_ = 0, clockOk_ = false;
        buf_.clear();
    }
    bool frozen() const { return have_ && (lostNs_ != 0 || pending_ > 0); }
    bool confirming() const { return !have_ && pending_ > 0; }
    double delayMs() const { return delayMs_; }
    double gapMs() const { return gapMs_; }
    int holds = 0, jumps = 0;

private:
    struct Sample {
        int64_t ts = 0;
        int64_t arrivedNs = 0;
        handcut::Hand hand{};
    };

    static Params BaseParams(const ClockParams &k) {
        Params p;
        p.holdS = k.holdS, p.jumpM = k.jumpM, p.jumpSpeed = k.jumpSpeed;
        p.flipDeg = k.flipDeg, p.confirmFrames = k.confirmFrames, p.confirmMaxS = k.confirmMaxS, p.snapM = k.snapM;
        return p;
    }

    static int64_t SampleTs(const handcut::Hand &h, int64_t nowNs) { return h.captureNs > 0 ? h.captureNs : nowNs; }

    bool Confirmed(const handcut::Hand &h, bool newFrame, int64_t nowNs, const ClockParams &k) {
        if (!newFrame) return pending_ >= k.confirmFrames;
        if (!pending_) pendingNs_ = nowNs, havePrevCand_ = false;
        if (pending_ > 0 && Plausible(candidate_, h, (nowNs - candidateNs_) / 1e9, BaseParams(k))) {
            prevCand_ = candidate_, prevCandArrivedNs_ = candidateNs_, havePrevCand_ = true;
            ++pending_;
        } else {
            pending_ = 1, havePrevCand_ = false;
        }
        candidate_ = h, candidateNs_ = nowNs;
        return pending_ >= k.confirmFrames || nowNs - pendingNs_ > int64_t(k.confirmMaxS * 1e9);
    }

    void SeedFresh(const handcut::Hand &h, int64_t nowNs, const ClockParams &k) {
        buf_.clear();
        wasLate_ = false;
        snapNs_ = 0;
        const int64_t ts = SampleTs(h, nowNs);
        const double off = double(nowNs - ts) * 1e-6;
        if (havePrevCand_) {
            const int64_t pts = SampleTs(prevCand_, prevCandArrivedNs_);
            const double gap = double(ts - pts) * 1e-6;
            if (gap >= 5.0 && gap <= 150.0) {
                const double poff = double(prevCandArrivedNs_ - pts) * 1e-6;
                buf_.push_back({pts, prevCandArrivedNs_, prevCand_});
                buf_.push_back({ts, nowNs, h});
                gapMs_ = std::clamp(gap, 8.0, 40.0);
                offMinMs_ = std::min(poff, off);
                lateMs_ = std::clamp(off - offMinMs_, 0.0, 40.0);
                delayMs_ = lateMs_ + gapMs_ + k.marginMs;
                clockOk_ = true;
            }
        }
        if (buf_.empty()) {
            buf_.push_back({ts, nowNs, h});
            if (!clockOk_ || std::fabs(off - offMinMs_) > 500.0) offMinMs_ = off;
            gapMs_ = clockOk_ ? gapMs_ : 16.67;
            lateMs_ = 0.0;
            delayMs_ = gapMs_ + k.marginMs;
            clockOk_ = true;
        }
        last_ = h;
        acceptNs_ = nowNs;
        have_ = true, pending_ = 0, lostNs_ = 0, havePrevCand_ = false;
    }

    void PushSample(const handcut::Hand &h, int64_t nowNs, const ClockParams &k) {
        const int64_t ts = SampleTs(h, nowNs);
        const double off = double(nowNs - ts) * 1e-6;
        if (!buf_.empty() && ts < buf_.back().ts - 1'000'000) {
            SeedFresh(h, nowNs, k);
            return;
        }
        if (!buf_.empty() && ts <= buf_.back().ts) {
            buf_.back().hand = h;
            last_ = h, acceptNs_ = nowNs;
            return;
        }
        if (!buf_.empty()) {
            const double camGap = double(ts - buf_.back().ts) * 1e-6;
            if (camGap > 5.0 && camGap < 150.0) gapMs_ += 0.12 * (camGap - gapMs_);
            const double sinceS = std::max(0.0, double(nowNs - buf_.back().arrivedNs) * 1e-9);
            offMinMs_ = std::min(offMinMs_ + 0.5 * sinceS, off);
        } else if (!clockOk_) {
            offMinMs_ = off;
        }
        if (std::fabs(off - offMinMs_) > 500.0) offMinMs_ = off;
        clockOk_ = true;
        const double late = std::clamp(off - offMinMs_, 0.0, 40.0);
        lateMs_ = std::max(late, lateMs_ + 0.02 * (late - lateMs_) - 0.05);
        buf_.push_back({ts, nowNs, h});
        while (buf_.size() > 6) buf_.pop_front();
        last_ = h, acceptNs_ = nowNs;
        pending_ = 0, lostNs_ = 0, havePrevCand_ = false;
    }

    void SegVel(size_t idx, double v[3]) const {
        double p0[3], p1[3];
        buf_[idx].hand.Palm(p0), buf_[idx + 1].hand.Palm(p1);
        const double dt = double(buf_[idx + 1].ts - buf_[idx].ts) * 1e-9;
        if (dt <= 1e-4) {
            v[0] = v[1] = v[2] = 0;
            return;
        }
        for (int c = 0; c < 3; ++c) v[c] = (p1[c] - p0[c]) / dt;
    }

    void ApplyLead(handcut::Hand &out, size_t segIdx, double u, const ClockParams &k) const {
        if (k.leadMs <= 0.0 || buf_.size() < 2) return;
        double vc[3], vp[3];
        SegVel(segIdx, vc);
        if (segIdx > 0) SegVel(segIdx - 1, vp);
        else std::memcpy(vp, vc, sizeof vp);
        const double f = std::clamp(u, 0.0, 1.0);
        double vel[3];
        for (int c = 0; c < 3; ++c) vel[c] = vp[c] + (vc[c] - vp[c]) * f;
        const double sp = std::sqrt(vel[0] * vel[0] + vel[1] * vel[1] + vel[2] * vel[2]);
        if (sp <= k.leadStillMps) return;
        const double capped = std::min(sp, k.leadMaxMps);
        const double gain = k.leadStillMps > 0 ? std::clamp((sp - k.leadStillMps) / k.leadStillMps, 0.0, 1.0) : 1.0;
        const double scale = (capped / sp) * gain * (k.leadMs * 1e-3);
        const double shift[3] = {vel[0] * scale, vel[1] * scale, vel[2] * scale};
        Translate(out, shift);
    }

    void EvalTimeline(double showTs, const ClockParams &k, handcut::Hand &out, bool &late) const {
        late = false;
        if (buf_.empty()) return;
        if (buf_.size() == 1 || showTs <= double(buf_.front().ts)) {
            out = buf_.front().hand;
            return;
        }
        for (size_t i = 0; i + 1 < buf_.size(); ++i) {
            if (double(buf_[i].ts) <= showTs && showTs <= double(buf_[i + 1].ts)) {
                const double span = double(buf_[i + 1].ts - buf_[i].ts);
                const double u = span > 0 ? std::clamp((showTs - double(buf_[i].ts)) / span, 0.0, 1.0) : 1.0;
                out = Lerp(buf_[i].hand, buf_[i + 1].hand, u);
                ApplyLead(out, i, u, k);
                return;
            }
        }
        // Newest frame is slightly late: carry on smoothly along the last segment up to extraMs.
        const size_t ia = buf_.size() - 2;
        const Sample &a = buf_[ia], &b = buf_.back();
        const double span = double(b.ts - a.ts);
        if (span <= 1e5) {
            out = b.hand;
            return;
        }
        const double over = std::min(showTs - double(b.ts), std::max(0.0, k.extraMs) * 1e6);
        const double u = 1.0 + over / span;
        out = Extrapolate(a.hand, b.hand, u);
        ApplyLead(out, ia, 1.0, k);
        late = true;
    }

    void ApplySnap(handcut::Hand &h, int64_t nowNs, const ClockParams &k) {
        if (!snapNs_ || k.snapEaseMs <= 0) return;
        const double dtMs = double(nowNs - snapNs_) * 1e-6;
        if (dtMs < 0) {
            snapNs_ = 0;
            return;
        }
        const float w = float(std::exp(-dtMs / k.snapEaseMs));
        if (w < 0.01f) {
            snapNs_ = 0;
            return;
        }
        for (int j = 0; j < 21; ++j)
            for (int c = 0; c < 3; ++c) h.p[j][c] += snapP_[j][c] * w;
        for (int c = 0; c < 3; ++c) {
            h.elbow[c] += snapElbow_[c] * w;
            h.pinchPoint[c] += snapPinch_[c] * w;
            h.contact[c] += snapContact_[c] * w;
        }
    }

    std::deque<Sample> buf_;
    handcut::Hand shown_{}, last_{}, candidate_{}, prevCand_{};
    bool have_ = false, havePrevCand_ = false, clockOk_ = false, wasLate_ = false;
    uint64_t frame_ = ~uint64_t(0);
    int pending_ = 0;
    int64_t lostNs_ = 0, acceptNs_ = 0, candidateNs_ = 0, prevCandArrivedNs_ = 0, pendingNs_ = 0, snapNs_ = 0;
    double offMinMs_ = 0, gapMs_ = 16.67, lateMs_ = 0, delayMs_ = 0;
    float snapP_[21][3]{}, snapElbow_[3]{}, snapPinch_[3]{}, snapContact_[3]{};
};

}  // namespace handhold
