// The camera hands' edge (handcamera.h): how far past the tracked hand its surface is drawn.
//
// The surface is drawn fatter than the tracked hand (Params::grow) and the key cuts it back to the
// hand's own outline: the headset's IR light makes the hand much brighter than a room a metre behind
// it. That fails when what's behind is as near as the hand: a desk, a keyboard, your lap. It's lit
// as brightly, so the key keeps it, and a band of it shows round every finger, drawn at the hand's
// depth (user, 2026-12-08: "warping the image around the fingertips", over a remote display, where
// the hands are at a desk). Brightness can't tell the two apart there, so the tracked shape has to:
// Background() measures how much of the picture just round the fingertips the key would keep, and
// Grow() draws the surface that much tighter (down to Params::tight).
//
// No GPU or SteamVR calls here (tests/handview_test.cpp).
#pragma once

#include "handcamera.h"

namespace handcamera {

// The key (handcamerashader.h does the same): how much of a pixel of brightness l (0..1) shows, the
// palm's being `palm`.
inline float Key(const Params &p, float l, float palm) {
    const float t = std::clamp((l / std::max(palm, 0.02f) - p.keyLo) / std::max(p.keyHi - p.keyLo, 1e-3f), 0.f, 1.f);
    return t * t * (3 - 2 * t);
}

namespace edge {
// the hand's bones (handcut::Hand's points, MediaPipe's order), and the palm's and the thumb's web's sides
constexpr int kBone[][2] = {{0, 1},  {1, 2},   {2, 3},   {3, 4},   {0, 5},   {5, 6},   {6, 7},   {7, 8},
                            {0, 9},  {9, 10},  {10, 11}, {11, 12}, {0, 13},  {13, 14}, {14, 15}, {15, 16},
                            {0, 17}, {17, 18}, {18, 19}, {19, 20}, {5, 9},   {9, 13},  {13, 17}, {2, 5}};
constexpr int kBones = sizeof kBone / sizeof kBone[0];
constexpr float kProbe = 0.018f;   // m past a fingertip's own radius: where the picture is probed, clear of the finger
constexpr float kClear = 0.010f;   // ...and a probe this near a bone (past its radius) is on the hand: left out
constexpr int kAround = 8;         // probes round each fingertip
constexpr int kEnough = 8;         // fewer left: no answer (a fist, a hand half out of the picture)

struct Seg {
    double ax, ay, bx, by, r;   // a bone in the picture (px), and how near it a pixel is the hand's
};
inline double Dist(const Seg &s, double x, double y) {
    const double dx = s.bx - s.ax, dy = s.by - s.ay, len2 = dx * dx + dy * dy;
    const double t = len2 > 1e-9 ? std::clamp(((x - s.ax) * dx + (y - s.ay) * dy) / len2, 0.0, 1.0) : 0.0;
    return std::hypot(x - (s.ax + t * dx), y - (s.ay + t * dy));
}
}  // namespace edge

// How much of the picture just round h's fingertips the key keeps (0: a dark room behind the hand,
// 1: all of it as bright as the palm), in rows y0.. of c's frame (`rows`, full width). Probes on a
// circle round each fingertip, those on either hand itself (`other`: the other hand, or null) left
// out. < 0: too few probes left to say.
inline float Background(const Cam &c, const handcut::Hand &h, const handcut::Hand *other, const Mat &head,
                        const std::vector<uint8_t> &rows, int y0, float palm, const Params &p) {
    edge::Seg segs[2 * edge::kBones];
    int nsegs = 0;
    Spot tips[5];
    for (const handcut::Hand *hand : {&h, other}) {
        if (!hand) continue;
        Spot s[21];
        for (int j = 0; j < 21; ++j) s[j] = See(c, head, hand->p[j]);
        if (hand == &h)
            for (int f = 0; f < 5; ++f) tips[f] = s[4 + 4 * f];
        for (const auto &b : edge::kBone) {
            const Spot &a = s[b[0]], &e = s[b[1]];
            if (!a.ok || !e.ok) continue;
            const double r = std::max({hand->radius[b[0]], hand->radius[b[1]], 0.008f}) + edge::kClear;
            segs[nsegs++] = {a.x, a.y, e.x, e.y, r * std::max(a.perM, e.perM)};
        }
    }
    const int w = c.cal.width, n = w > 0 ? int(rows.size()) / w : 0;
    float sum = 0;
    int cnt = 0;
    for (int f = 0; f < 5; ++f) {
        const Spot &t = tips[f];
        if (!Usable(c, t)) continue;
        const double ring = (h.radius[4 + 4 * f] + edge::kProbe) * t.perM;
        for (int i = 0; i < edge::kAround; ++i) {
            const double a = i * 2 * M_PI / edge::kAround, x = t.x + ring * std::cos(a), y = t.y + ring * std::sin(a);
            const int px = int(x), py = int(y) - y0;
            if (px < 1 || px >= w - 1 || py < 1 || py >= n - 1 || std::hypot(x - c.cal.cx, y - c.cal.cy) > c.usable) continue;
            bool onHand = false;
            for (int k = 0; k < nsegs && !onHand; ++k) onHand = edge::Dist(segs[k], x, y) < segs[k].r;
            if (onHand) continue;
            int l = 0;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) l += rows[size_t(py + dy) * w + px + dx];
            sum += Key(p, l / 9.f / 255.f, palm), ++cnt;
        }
    }
    return cnt >= edge::kEnough ? sum / cnt : -1.f;
}

// How far past the tracked hand to draw, for that much kept round it (Background): p.grow with a
// dark room behind the hand, where the key cuts the outline, down to p.tight with half or more of
// it as bright as the hand. p.tight at p.grow or more: never tighter.
inline float Grow(const Params &p, float behind) {
    const float t = std::clamp((behind - 0.15f) / 0.35f, 0.f, 1.f);
    return p.grow - (p.grow - std::min(p.tight, p.grow)) * t;
}

}  // namespace handcamera
