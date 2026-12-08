// Thumb and finger touches that meet on the avatar's hand too. A game like VRChat takes the
// skeleton's bone turns, not its lengths, and puts them on an avatar's hand of its own size. A
// real thumb touching a finger then often stops short of it on the avatar, or goes through it,
// because the avatar's thumb and fingers aren't your lengths.
//
// While your real thumb tip is near a fingertip, this bends the skeleton's thumb (and a little of
// that finger) so that on a typical adult hand (kTypical) the two tips meet, a pad apart, then
// puts those turns on your own skeleton, blended in by how near the real tips are. An open hand
// is left as it was. The bones keep your lengths: only the thumb's and the touched finger's turns
// change. Plain math with no OpenVR, so pointer/tests/handtouch-test.cpp checks it offline.
//
// The bend is a few passes of CCD (cyclic coordinate descent): each joint of the chain, from the
// last to the first, turns so the chain's tip points at the target, the first joints turning less.
// The ring and little fingers come further to meet the thumb, as real ones do.
#pragma once

#include "skeleton.h"

#include <cmath>
#include <initializer_list>

namespace fthand {

struct TouchSettings {
    bool on = true;              // HANDS_TOUCH_MEET
    double nearMm = 20;          // real thumb tip this near a fingertip: touching (the tip points sit 1-2 cm apart pad to pad)
    double farMm = 45;           // it starts to blend in from this far
    double padMm = 8;            // the gap left between the skeleton's tips when touching
    double fingerShare = 0.25;   // how much of the way the finger comes to meet the thumb (0: only the thumb moves)
};

namespace touch {

// ft-hands' landmarks (MediaPipe's): the thumb tip, and the index, middle, ring and little tips.
constexpr int kThumbTipJoint = 4;
constexpr int kTipJoint[4] = {8, 12, 16, 20};
// SteamVR's bones: the thumb's chain (metacarpal, proximal, distal) and its tip; each finger's
// chain (proximal, middle, distal) and its tip.
constexpr int kThumbChain[3] = {2, 3, 4};
constexpr int kThumbTip = 5;
inline int FingerChain(int f, int k) { return 7 + 5 * f + k; }
inline int FingerTip(int f) { return 10 + 5 * f; }

// A typical adult hand's bone lengths (m), each bone's offset from its parent: the thumb's 2-5 and
// each finger's metacarpal to tip. Rounded averages from hand anthropometry; the metacarpal bone
// sits a fifth of the way from the wrist to the knuckle, as skeleton.h puts it.
constexpr double kTypicalThumb[4] = {0.025, 0.046, 0.032, 0.024};
constexpr double kTypicalFinger[4][5] = {
    {0.014, 0.054, 0.040, 0.023, 0.018},   // index
    {0.013, 0.052, 0.045, 0.026, 0.019},   // middle
    {0.012, 0.047, 0.041, 0.026, 0.019},   // ring
    {0.011, 0.043, 0.033, 0.018, 0.017},   // little
};

inline double Smooth(double t) {
    t = t < 0 ? 0 : (t > 1 ? 1 : t);
    return t * t * (3 - 2 * t);
}

inline Quat Slerp(Quat a, Quat b, double t) {
    double d = a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z;
    if (d < 0) b = {-b.w, -b.x, -b.y, -b.z}, d = -d;
    if (d > 0.9995)
        return Normalized({a.w + (b.w - a.w) * t, a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t});
    const double th = std::acos(d), s = std::sin(th), wa = std::sin((1 - t) * th) / s, wb = std::sin(t * th) / s;
    return {a.w * wa + b.w * wb, a.x * wa + b.x * wb, a.y * wa + b.y * wb, a.z * wa + b.z * wb};
}

// The turn taking unit vector a onto unit vector b.
inline Quat FromTo(Vec3 a, Vec3 b) {
    const Vec3 c = md::Cross(a, b);
    const double w = 1 + md::Dot(a, b);
    if (w < 1e-9) return Quat{};   // opposite: leave it (CCD's next joint takes over)
    return Normalized({w, c.x, c.y, c.z});
}

// The hand's bones up to the little finger's tip, in parent space (l) and model space (g).
struct Skel {
    static constexpr int N = 26;
    Pose l[N], g[N];
    void Fk(int from) {
        for (int b = from; b < N; ++b) g[b] = skel::kParent[b] < 0 ? l[b] : g[skel::kParent[b]] * l[b];
    }
    // Turn joint j by r in model space, about its own position.
    void Turn(int j, const Quat &r) {
        const Quat q = Normalized(r * g[j].q);
        l[j].q = Normalized(Conj(g[skel::kParent[j]].q) * q);
        Fk(j);
    }
};

// Moves bone `tip` toward `target` by turning the chain's joints, last first. Each joint turns by
// gain of the way, at most maxDeg a pass, so it settles instead of snapping.
inline void Ccd(Skel &s, const int *chain, const double *gain, int n, int tip, Vec3 target, int passes, double maxDeg) {
    const double maxRad = maxDeg * M_PI / 180;
    for (int it = 0; it < passes; ++it)
        for (int k = n - 1; k >= 0; --k) {
            const int j = chain[k];
            const Vec3 a = s.g[tip].p - s.g[j].p, b = target - s.g[j].p;
            if (md::Dot(a, a) < 1e-12 || md::Dot(b, b) < 1e-12) continue;
            const Quat r = FromTo(md::Normalize(a), md::Normalize(b));
            const Vec3 axis{r.x, r.y, r.z};
            const double len = md::Length(axis);
            double angle = 2 * std::atan2(len, r.w) * gain[k];
            if (angle > maxRad) angle = maxRad;
            if (len < 1e-12 || angle < 1e-7) continue;
            s.Turn(j, AxisAngle(axis * (1 / len), angle * 180 / M_PI));
        }
}

// Bends the thumb (and fingerShare of finger f) so the thumb tip meets f's tip, pad apart.
inline void Solve(Skel &s, int f, double pad, double fingerShare) {
    static const double thumbGain[3] = {0.5, 0.9, 1.0}, fingerGain[3] = {0.6, 0.8, 1.0};
    static const double reach[4] = {1.0, 1.0, 2.0, 2.4};   // the ring and little fingers come further
    const int tip = FingerTip(f);
    const double share = std::fmin(0.6, fingerShare * reach[f]);
    if (share > 0) {
        const int chain[3] = {FingerChain(f, 0), FingerChain(f, 1), FingerChain(f, 2)};
        Ccd(s, chain, fingerGain, 3, tip, s.g[tip].p + (s.g[kThumbTip].p - s.g[tip].p) * share, 6, 12);
    }
    for (int round = 0; round < 5; ++round) {
        Vec3 dir = s.g[kThumbTip].p - s.g[tip].p;
        dir = md::Dot(dir, dir) > 1e-12 ? md::Normalize(dir) : Vec3{};
        Ccd(s, kThumbChain, thumbGain, 3, kThumbTip, s.g[tip].p + dir * pad, 10, 15);
    }
}

// Your bones with a typical hand's lengths: each bone's offset keeps its direction.
inline Skel Typical(const Pose bones[kBones]) {
    Skel s;
    for (int b = 0; b < Skel::N; ++b) s.l[b] = bones[b];
    auto resize = [&](int b, double len) {
        const double now = md::Length(s.l[b].p);
        if (now > 1e-9) s.l[b].p = s.l[b].p * (len / now);
    };
    for (int i = 0; i < 4; ++i) resize(2 + i, kTypicalThumb[i]);
    for (int f = 0; f < 4; ++f)
        for (int i = 0; i < 5; ++i) resize(6 + 5 * f + i, kTypicalFinger[f][i]);
    s.Fk(0);
    return s;
}

}  // namespace touch

// How near the real thumb tip is to each fingertip (index to little), 0 (farMm or more) to 1
// (nearMm or less).
inline void TouchWeights(const HandJoints &h, const TouchSettings &t, double w[4]) {
    const double span = std::fmax(1.0, t.farMm - t.nearMm);
    for (int f = 0; f < 4; ++f) {
        const double mm = md::Length(h.joint[touch::kThumbTipJoint].p - h.joint[touch::kTipJoint[f]].p) * 1000;
        w[f] = touch::Smooth((t.farMm - mm) / span);
    }
}

// The skeleton's thumb and touched finger turned so the touch shows on the avatar (above). Changes
// c.bones: the thumb's and the touched fingers' turns, and the aux bones that copy them.
inline void MeetTouches(HandController &c, const double w[4], const TouchSettings &t) {
    // the two nearest fingers: a thumb sliding from one to the next blends between them
    int a = -1, b = -1;
    for (int f = 0; f < 4; ++f) {
        if (w[f] <= 0) continue;
        if (a < 0 || w[f] > w[a]) b = a, a = f;
        else if (b < 0 || w[f] > w[b]) b = f;
    }
    if (!t.on || a < 0) return;
    const double pad = t.padMm / 1000, share = std::fmax(0.0, std::fmin(0.5, t.fingerShare));
    const touch::Skel base = touch::Typical(c.bones);
    touch::Skel sa = base, sb = base;
    touch::Solve(sa, a, pad, share);
    if (b >= 0) touch::Solve(sb, b, pad, share);
    const double wa = std::fmin(1.0, w[a]), wb = b >= 0 ? std::fmin(1.0, w[b]) : 0;
    // the second finger's share: half when the two are as near (the thumb between them), none once
    // the nearest is clearly nearer (0.3 apart, about 6 mm), so a touch goes to the finger it's on
    const double mix = std::fmax(0.0, 0.5 * (1 - (wa - wb) / 0.3));
    auto put = [&](int bone) {
        Quat q = sa.l[bone].q;
        if (b >= 0) q = touch::Slerp(q, sb.l[bone].q, mix);
        c.bones[bone].q = Normalized(touch::Slerp(base.l[bone].q, q, wa));
    };
    for (int k : touch::kThumbChain) put(k);
    if (share > 0)
        for (int f : {a, b})
            if (f >= 0)
                for (int k = 0; k < 3; ++k) put(touch::FingerChain(f, k));
    // the aux bones copy each finger's last bone before the tip, in model space
    Pose m[kBones];
    for (int bone = 0; bone < kBones; ++bone) m[bone] = skel::kParent[bone] < 0 ? c.bones[bone] : m[skel::kParent[bone]] * c.bones[bone];
    for (int x = 0; x < 5; ++x) c.bones[26 + x] = Inverse(m[0]) * m[skel::kAuxOf[x]];
}

}  // namespace fthand
