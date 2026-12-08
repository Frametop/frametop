// Angular velocity of a rotation over time, for predicting rotations between camera frames (like Meta's hand pose
// filter does with its angular velocity filters and extrapolation offsets).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

#include "fht/math.h"

namespace fht {

// Rotation by |v| radians about v (a rotation vector).
inline Quat quat_exp(Vec3 v) {
    float a = length(v);
    if (a < 1e-9f) return {};
    float s = std::sin(a * 0.5f) / a;
    return {std::cos(a * 0.5f), v.x * s, v.y * s, v.z * s};
}

// Rotation vector (axis × angle, radians, shortest way) of a unit quaternion.
inline Vec3 quat_log(Quat q) {
    if (q.w < 0) q = {-q.w, -q.x, -q.y, -q.z};
    float s = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z);
    if (s < 1e-9f) return {};
    float a = 2.0f * std::atan2(s, q.w);
    return Vec3{q.x, q.y, q.z} * (a / s);
}

// Angular velocity (rad/s) of q in the frame q is applied from (q_next ≈ exp(ω·dt)·q), from new samples only,
// low-passed; a step faster than max_rad_s is a tracking jump and is clamped to it.
class AngularVelocity {
public:
    void set(float cutoff_hz, float max_rad_s) {
        cutoff_hz_ = cutoff_hz;
        max_ = max_rad_s;
    }
    void reset() { have_ = false; w_ = {}; }
    // `ts` in ns (any clock; only differences are used). A repeated ts changes nothing.
    Vec3 update(Quat q, int64_t ts) {
        if (have_ && ts != ts_) {
            float dt = static_cast<float>(ts - ts_) * 1e-9f;
            if (dt > 0 && dt < 0.2f) {
                Vec3 raw = quat_log(q * conjugate(q_)) * (1.0f / dt);
                float l = length(raw);
                if (l > max_) raw = raw * (max_ / l);
                float tau = 1.0f / (2.0f * 3.14159265f * cutoff_hz_);
                w_ = w_ + (raw - w_) * (1.0f / (1.0f + tau / dt));
            } else {
                w_ = {};
            }
        } else if (!have_) {
            w_ = {};
        }
        have_ = true;
        q_ = q;
        ts_ = ts;
        return w_;
    }
    Vec3 value() const { return w_; }

private:
    float cutoff_hz_ = 8, max_ = 8;
    bool have_ = false;
    Quat q_{};
    int64_t ts_ = 0;
    Vec3 w_{};
};

}  // namespace fht
