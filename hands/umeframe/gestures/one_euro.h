// One Euro filter (Casiez et al. 2012): little smoothing at speed, lots when still.
#pragma once
#include <cmath>
#include <cstdint>

#include "fht/math.h"

namespace fht {

struct OneEuroParams {
    float min_cutoff_hz = 1.0f;
    float beta = 0.7f;
    float d_cutoff_hz = 1.0f;
};

class OneEuroFilter {
public:
    explicit OneEuroFilter(OneEuroParams p = {}) : p_(p) {}
    void set_params(OneEuroParams p) { p_ = p; }
    void reset() { init_ = false; }

    float filter(float x, int64_t t_ns) {
        if (!init_) {
            init_ = true;
            x_ = x;
            dx_ = 0;
            t_ = t_ns;
            return x;
        }
        float dt = static_cast<float>(t_ns - t_) * 1e-9f;
        t_ = t_ns;
        if (dt <= 0) return x_;
        float dx = (x - x_) / dt;
        dx_ += alpha(p_.d_cutoff_hz, dt) * (dx - dx_);
        float cutoff = p_.min_cutoff_hz + p_.beta * std::fabs(dx_);
        x_ += alpha(cutoff, dt) * (x - x_);
        return x_;
    }

private:
    static float alpha(float cutoff, float dt) {
        float tau = 1.0f / (2.0f * 3.14159265f * cutoff);
        return 1.0f / (1.0f + tau / dt);
    }
    OneEuroParams p_;
    bool init_ = false;
    float x_ = 0, dx_ = 0;
    int64_t t_ = 0;
};

class OneEuroVec3 {
public:
    explicit OneEuroVec3(OneEuroParams p = {}) : x_(p), y_(p), z_(p) {}
    void set_params(OneEuroParams p) { x_.set_params(p); y_.set_params(p); z_.set_params(p); }
    void reset() { x_.reset(); y_.reset(); z_.reset(); }
    Vec3 filter(Vec3 v, int64_t t_ns) {
        return {x_.filter(v.x, t_ns), y_.filter(v.y, t_ns), z_.filter(v.z, t_ns)};
    }

private:
    OneEuroFilter x_, y_, z_;
};

// One Euro on a rotation (Meta filters wrist rotations as quaternions, not per component): the cutoff follows the
// angular speed in rad/s, and the step is a slerp. beta here is per rad/s.
class OneEuroQuat {
public:
    explicit OneEuroQuat(OneEuroParams p = {}) : p_(p) {}
    void set_params(OneEuroParams p) { p_ = p; }
    void reset() { init_ = false; }

    Quat filter(Quat q, int64_t t_ns) {
        if (!init_) {
            init_ = true;
            q_ = q;
            w_ = 0;
            t_ = t_ns;
            return q;
        }
        float dt = static_cast<float>(t_ns - t_) * 1e-9f;
        t_ = t_ns;
        if (dt <= 0) return q_;
        float d = q.w * q_.w + q.x * q_.x + q.y * q_.y + q.z * q_.z;
        if (d < 0) { q = {-q.w, -q.x, -q.y, -q.z}; d = -d; }
        float angle = 2.0f * std::acos(std::fmin(1.0f, d));  // rotation from the filtered pose to the new one
        w_ += alpha(p_.d_cutoff_hz, dt) * (angle / dt - w_);
        float a = alpha(p_.min_cutoff_hz + p_.beta * std::fabs(w_), dt);
        q_ = slerp(q_, q, a);
        return q_;
    }

private:
    static float alpha(float cutoff, float dt) {
        float tau = 1.0f / (2.0f * 3.14159265f * cutoff);
        return 1.0f / (1.0f + tau / dt);
    }
    static Quat slerp(Quat a, Quat b, float t) {
        float d = a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z;
        if (d < 0) { b = {-b.w, -b.x, -b.y, -b.z}; d = -d; }
        Quat r;
        if (d > 0.9995f) {
            r = {a.w + t * (b.w - a.w), a.x + t * (b.x - a.x), a.y + t * (b.y - a.y), a.z + t * (b.z - a.z)};
        } else {
            float th = std::acos(d), s = std::sin(th);
            float wa = std::sin((1 - t) * th) / s, wb = std::sin(t * th) / s;
            r = {wa * a.w + wb * b.w, wa * a.x + wb * b.x, wa * a.y + wb * b.y, wa * a.z + wb * b.z};
        }
        float n = std::sqrt(r.w * r.w + r.x * r.x + r.y * r.y + r.z * r.z);
        return n > 1e-6f ? Quat{r.w / n, r.x / n, r.y / n, r.z / n} : a;
    }
    OneEuroParams p_;
    bool init_ = false;
    Quat q_{};
    float w_ = 0;
    int64_t t_ = 0;
};

}  // namespace fht
