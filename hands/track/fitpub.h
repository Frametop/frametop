// A fitted skeleton (skel::Fit) as the hands file's records (include/fh_hands.h): what
// ft-hands publishes for a hand (io.cpp), and what ft-fitreplay hands its predictors, so a
// prediction is measured on the bytes a reader gets.
#pragma once

#include "skeleton.h"

#include <cstdint>
#include <cstring>

extern "C" {
#include "../include/fh_hands.h"
}

namespace fitpub {

static_assert(sizeof(fh_hand_fit_t::angles) / sizeof(float) == skel::kAngles, "fh_hand_fit_t angles");
static_assert(sizeof(fh_hand_motion_t::angle_rate) / sizeof(float) == skel::kAngles, "fh_hand_motion_t angle_rate");

// The version 2 record: zero but for the id when the hand has no skeleton.
inline void fill_fit(const skel::Fit &f, uint32_t id, uint64_t capture_ns, fh_hand_fit_t &o) {
    std::memset(&o, 0, sizeof o);
    o.id = id;
    if (!f.valid) return;
    auto put = [](float *out, V3 v) {
        for (int k = 0; k < 3; ++k) out[k] = float(v[k]);
    };
    o.flags = FH_FIT_VALID | FH_FIT_ELBOW_HEAD_UP | (f.side > 0 ? FH_FIT_RIGHT : 0) | (f.settled >= 1 ? FH_FIT_SETTLED : 0) |
              (f.flipped ? FH_FIT_FLIPPED : 0);
    o.tracked_ns = capture_ns;
    for (int i = 0; i < 21; ++i) {
        put(o.joints[i].p, f.pts[i]);
        o.joints[i].radius = float(f.radius[i]);
        double q[4];
        skel::to_quat(f.frames[i], q);
        for (int k = 0; k < 4; ++k) o.joints[i].q[k] = float(q[k]);
    }
    for (int b = 0; b < 20; ++b) o.bone_len[b] = float(f.len[b]);
    for (int a = 0; a < skel::kAngles; ++a) o.angles[a] = float(f.qf[a]);
    put(o.elbow, f.elbow);
    o.elbow_conf = 0;
    put(o.pinch_point, (f.pts[5] + f.pts[9]) * 0.5);
    put(o.contact, (f.pts[4] + f.pts[8]) * 0.5);
    o.pinch_d[0] = float(norm(f.pts[4] - f.pts[8]));
    o.pinch_d[1] = float(norm(f.pts[4] - f.pts[12]));
    o.fit_rms = float(f.rms);
    o.settled = float(f.settled);
    put(o.vel_head, f.vel);
    put(o.angvel_head, f.angvel);
}

// The version 4 record. views: the cameras the hand was measured in this frame.
inline void fill_motion(const skel::Fit &f, uint32_t id, int views, fh_hand_motion_t &o) {
    std::memset(&o, 0, sizeof o);
    o.id = id;
    if (!f.valid) return;
    o.flags = FH_MOTION_VALID;
    for (int k = 0; k < 3; ++k) o.vel[k] = float(f.fast.vel[k]), o.angvel[k] = float(f.fast.angvel[k]);
    for (int a = 0; a < skel::kAngles; ++a) o.angle_rate[a] = float(f.fast.dq[a]);
    o.hidden = f.hidden, o.doubted = f.doubted, o.views = uint32_t(views > 0 ? views : 0);
}

}   // namespace fitpub
