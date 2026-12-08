// The hand controllers' aim: Frametop's own hand ray (hands/include/fh_ray.h), so a hand points in
// SteamVR's menus, room setup and games the way it does on Frametop's panels (user, 2026-12-06: the
// controller's ray came "out of my palm" and "jumps when I do tapping"). The ray runs from the body
// model's shoulder through the index and middle knuckles, starts just ahead of them, and is One Euro
// filtered, steadier while the trigger is held. Until then the aim was the palm's own direction,
// unfiltered: the noisiest thing tracked, and a pinch tilts it (fh_ray.h, "Hand direction").
//
// In a VR game with the dashboard closed (Held) the shoulder goes: the hand's own frame
// (heldpose.h, HeldFrame), twisting freely as a held controller would (user, 2026-12-06:
// "disable the shoulder connection and allow full twisting of the hands as if we were holding the 3D
// motion controls"), One Euro filtered the same way.
//
// Everything in SteamVR's raw space, seconds on CLOCK_MONOTONIC (ft-hands' capture times).
#pragma once

#include "pose.h"

#include "../../../hands/include/fh_ray.h"

namespace fthand {

class RayAim {
public:
    // The head at the frame's capture time t, and the wrists seen in it: the body model's turn.
    void Body(double t, const Pose &head, const Vec3 *wrists, int n) {
        fhray::V3 w[4];
        for (int i = 0; i < n && i < 4; ++i) w[i] = V(wrists[i]);
        const fhray::V3 up = V(Rotate(head.q, {0, 1, 0}));
        body_.Update(t, V(head.p), V(Rotate(head.q, {0, 0, -1})), w, n < 4 ? n : 4, &up);
    }

    // One side's frame: its knuckle point (index and middle) and its thumb side (for the roll), at
    // capture time t, arrived at now; held: its trigger is down. The aim pose (-Z along the ray).
    Pose Aim(int right, Vec3 knuckles, Vec3 thumbSide, double t, double now, bool held) {
        Side &s = side_[right ? 1 : 0];
        const fhray::V3 kNow = V(knuckles);
        if (!s.have || t - s.t > 0.3) s.filter.Reset(), s.have = false;
        fhray::V3 vk;
        if (s.have && t > s.t) vk = (kNow - s.k) * (1 / (t - s.t));
        s.k = kNow, s.t = t, s.have = true;
        const fhray::V3 k = kNow + vk * p_.predict;
        const fhray::V3 sh = body_.Shoulder(right ? 1 : 0);
        fhray::Ray raw;
        raw.dir = fhray::Norm(k - sh);
        raw.origin = k + raw.dir * p_.originAhead;
        s.filter.SetHeld(held);
        s.filter.Sample(raw, fhray::Len(kNow - sh), t, now);
        s.thumbSide = thumbSide;
        return AimAt(right, now);
    }

    // The aim at now, between frames: the filter on its way to the newest frame (fh_smooth.h). Taken
    // every SteamVR frame (motion.h); taken only as a frame came, it showed the frame before.
    Pose AimAt(int right, double now) {
        Side &s = side_[right ? 1 : 0];
        const fhray::Ray r = s.filter.At(now);
        const Vec3 o{r.origin.x, r.origin.y, r.origin.z}, d{r.dir.x, r.dir.y, r.dir.z};
        return {o, skel::Aimed(o - d, o, s.thumbSide)};
    }

    // A game's controller: the hand's own frame (heldpose.h, in the room), filtered.
    Pose Held(int right, const Pose &hand, double t, double now, bool held) {
        HeldSide &s = held_[right ? 1 : 0];
        if (!s.have || t - s.t > 0.3) s.fwd.Reset(), s.up.Reset(), s.at.Reset();
        s.t = t, s.have = true;
        const fhsmooth::Params turn{held ? p_.holdMinCutoff : p_.minCutoff, p_.beta, p_.dCutoff};
        s.fwd.Set(turn), s.up.Set(turn), s.at.Set({p_.originMinCutoff, p_.originBeta, p_.dCutoff});
        s.fwd.Sample(V(Rotate(hand.q, {0, 0, -1})), t, now);
        s.up.Sample(V(Rotate(hand.q, {0, 1, 0})), t, now);
        s.at.Sample(V(hand.p), t, now);
        return HeldAt(right, now);
    }

    // Held's frame at now, between frames (as AimAt).
    Pose HeldAt(int right, double now) {
        HeldSide &s = held_[right ? 1 : 0];
        const fhray::V3 f = s.fwd.At(now), u = s.up.At(now), o = s.at.At(now);
        const Vec3 at{o.x, o.y, o.z}, fwd{f.x, f.y, f.z};
        return {at, skel::Aimed(at - fwd, at, {u.x, u.y, u.z})};
    }

private:
    static fhray::V3 V(Vec3 v) { return {v.x, v.y, v.z}; }
    struct Side {
        fhray::RayFilter filter;
        fhray::V3 k;
        Vec3 thumbSide{1, 0, 0};
        double t = 0;
        bool have = false;
    };
    struct HeldSide {
        fhsmooth::Direction fwd, up;
        fhsmooth::Point3 at;
        double t = 0;
        bool have = false;
    };
    HeldSide held_[2];
    fhray::Params p_;
    fhray::Body body_{p_};
    Side side_[2];
};

}  // namespace fthand
