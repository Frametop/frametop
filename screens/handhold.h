// The drawn hands between, across and past ft-hands' frames (ft-handview). The tracking comes about
// 30 times a second, so a hand drawn as each frame comes steps along; and when the tracking loses a
// hand, or misreads one for a frame, the drawn hand vanished or jumped about. User, 2026-10-13:
// "implement interpolation for the rendered hands so that they feel smoother", and "if the hand is
// lost it's preferable the rendered hand display freeze instead of make impossible movements, spaz
// out, or vanish until a few seconds have passed". Per side, so:
// - Interpolation: a new frame's jump, from the pose drawn (carried on by the hand's velocity to now,
//   as handcut::Hands carries a frame) to the new frame's, fades out joint by joint, by
//   exp(-elapsed / fadeMs), counted in display ticks from the tick before the frame was taken. What
//   fades is the jump laid over the new frame, not the pose drawn: the new frame moves on as it is
//   predicted (handcut::Hands moves it ahead to when it's shown), with the jump shrinking on top.
//   Until 2026-12-13 the jump faded linearly over the time since the frame before, starting from
//   nothing on the tick the frame was taken. 60 Hz frames are read on 90 Hz ticks 11 and 22 ms apart,
//   so the tick a frame came showed none of it, two frames in a row piled their jumps up, and the tick
//   after let most of it go at once: the fingers and a turning wrist moved on one tick in three, and a
//   palm speeding up crawled then leapt (user, 2026-12-13: the drawn hands "run at a lower framerate
//   than the actual tracking frames"). screens/tools/hand-smoothness.cpp measures it on a recording.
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

namespace handhold {

struct Params {
    double holdS = 3.0;           // a lost hand stays, frozen, this long
    double fadeMs = 16;           // a new frame's jump fades with this time constant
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

// h + (from - to) k, joint by joint: H with K of the jump from TO back to FROM still on it (the side, the ids
// and the flags are h's)
inline handcut::Hand Offset(const handcut::Hand &h, const handcut::Hand &from, const handcut::Hand &to, double k) {
    handcut::Hand o = h;
    const float u = float(std::clamp(k, 0.0, 1.0));
    auto add = [u](const float *x, const float *a, const float *b, float *out, int n) {
        for (int i = 0; i < n; ++i) out[i] = x[i] + (a[i] - b[i]) * u;
    };
    for (int j = 0; j < 21; ++j) add(h.p[j], from.p[j], to.p[j], o.p[j], 3);
    add(h.radius, from.radius, to.radius, o.radius, 21);
    add(h.bone, from.bone, to.bone, o.bone, 20);
    add(h.elbow, from.elbow, to.elbow, o.elbow, 3);
    add(h.pinchPoint, from.pinchPoint, to.pinchPoint, o.pinchPoint, 3);
    add(h.contact, from.contact, to.contact, o.contact, 3);
    return o;
}

class Side {
public:
    // Once per tick: the tracked hand now (null: not tracked), the hands frame counter (handcut::Hands
    // ::frame()), now (CLOCK_MONOTONIC ns). The pose to draw, or null: nothing to draw.
    const handcut::Hand *Update(const handcut::Hand *hand, uint64_t frame, int64_t nowNs, const Params &k) {
        const bool newFrame = frame != frame_;
        frame_ = frame;
        sinceS_ = tickNs_ ? std::clamp((nowNs - tickNs_) / 1e9, 0.0, kCarryMaxS) : 0.0;
        tickNs_ = nowNs;
        if (!hand) {
            pending_ = 0;
            if (!have_) return nullptr;
            if (!lostNs_) lostNs_ = nowNs, ++holds;
            if (nowNs - lostNs_ > int64_t(k.holdS * 1e9)) return have_ = false, nullptr;
            return &shown_;
        }
        bool took = false;   // a frame taken this tick (Accept starts its fade, a tick's worth gone)
        if (!have_) {   // first seen, or back after the hold: no pose to blend from
            if (!Confirmed(*hand, newFrame, nowNs, k)) return nullptr;
            took = true;
            Accept(*hand, nowNs, true, k);
        } else if (newFrame) {
            const bool back = lostNs_ != 0;
            took = true;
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
        if (!took) fade_ *= Decay(sinceS_, k);
        shown_ = fade_ * Jump(from_, to_) < 1e-6 ? *hand : Offset(*hand, from_, to_, fade_);
        return &shown_;
    }
    // Drop the hand now (Room View, a controller in it, no head pose).
    void Reset() { have_ = false, pending_ = 0, lostNs_ = 0; }
    bool frozen() const { return have_ && (lostNs_ != 0 || pending_ > 0); }
    // A frame blending in: a jump of half a millimetre or more at some joint still shrinking (a hand
    // held still blends nothing, so it isn't drawn again for it).
    bool blending(int64_t nowNs) const {
        const double left = fade_ * Decay(std::max(0.0, (nowNs - tickNs_) / 1e9), k_);
        return have_ && !frozen() && left * Jump(from_, to_) >= 0.0005;
    }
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
        from_ = snap ? h : Carried(shown_, sinceS_), to_ = h;
        fade_ = snap ? 0 : Decay(sinceS_, k);
        k_ = k;
        acceptNs_ = nowNs;
        last_ = h;
        if (snap) shown_ = h;
        have_ = true, pending_ = 0, lostNs_ = 0;
    }
    // How much of a jump is left after s seconds.
    static double Decay(double s, const Params &k) { return k.fadeMs > 0 ? std::exp(-s * 1000 / k.fadeMs) : 0; }
    // The farthest any joint is between two poses.
    static double Jump(const handcut::Hand &a, const handcut::Hand &b) {
        double m = 0;
        for (int j = 0; j < 21; ++j) {
            const double dx = a.p[j][0] - b.p[j][0], dy = a.p[j][1] - b.p[j][1], dz = a.p[j][2] - b.p[j][2];
            m = std::max(m, dx * dx + dy * dy + dz * dz);
        }
        return std::sqrt(m);
    }
    // The pose drawn, moved on `s` seconds by its velocity (that of the hand it was drawn from).
    static handcut::Hand Carried(const handcut::Hand &h, double s) {
        handcut::Hand o = h;
        auto move = [&](float p[3]) {
            for (int i = 0; i < 3; ++i) p[i] += float(h.v[i] * s);
        };
        for (auto &p : o.p) move(p);
        move(o.elbow), move(o.pinchPoint), move(o.contact);
        return o;
    }
    static constexpr double kCarryMaxS = 0.05;   // a longer gap between ticks isn't carried past this
    // drawn, drawn when the last frame was taken (carried to then), that frame as it was then, last taken, waiting
    handcut::Hand shown_{}, from_{}, to_{}, last_{}, candidate_{};
    int64_t tickNs_ = 0;   // the last Update
    double sinceS_ = 0;    // since the one before
    bool have_ = false;
    uint64_t frame_ = ~uint64_t(0);
    int pending_ = 0;
    int64_t lostNs_ = 0, acceptNs_ = 0, candidateNs_ = 0, pendingNs_ = 0;
    double fade_ = 0;      // how much of the jump from_ - to_ is still laid over the hand
    Params k_;             // the fade's time constant, for blending()
};

}  // namespace handhold
