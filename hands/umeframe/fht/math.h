// Small vector / quaternion helpers. Right-handed, meters, OpenXR conventions.
#pragma once
#include <cmath>

namespace fht {

struct Vec3 {
    float x = 0, y = 0, z = 0;
};

inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator-(Vec3 a) { return {-a.x, -a.y, -a.z}; }
inline Vec3 operator*(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline Vec3 operator*(float s, Vec3 a) { return a * s; }
inline float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(Vec3 a, Vec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float length(Vec3 a) { return std::sqrt(dot(a, a)); }
inline float distance(Vec3 a, Vec3 b) { return length(a - b); }
inline Vec3 normalize(Vec3 a, Vec3 fallback = {0, 0, -1}) {
    float l = length(a);
    return l > 1e-6f ? a * (1.0f / l) : fallback;
}
inline Vec3 lerp(Vec3 a, Vec3 b, float t) { return a + (b - a) * t; }
inline float clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }

struct Quat {
    float w = 1, x = 0, y = 0, z = 0;
};

inline Quat operator*(Quat a, Quat b) {
    return {a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
            a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
            a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w};
}

inline Vec3 rotate(Quat q, Vec3 v) {
    // v' = v + 2w(u x v) + 2 u x (u x v), u = (x, y, z)
    Vec3 u{q.x, q.y, q.z};
    Vec3 t = cross(u, v) * 2.0f;
    return v + t * q.w + cross(u, t);
}

// Rotation whose columns are the (orthonormal) axes x, y, z.
inline Quat quat_from_basis(Vec3 x, Vec3 y, Vec3 z) {
    float m00 = x.x, m01 = y.x, m02 = z.x;
    float m10 = x.y, m11 = y.y, m12 = z.y;
    float m20 = x.z, m21 = y.z, m22 = z.z;
    float tr = m00 + m11 + m22;
    Quat q;
    if (tr > 0) {
        float s = std::sqrt(tr + 1.0f) * 2;
        q = {0.25f * s, (m21 - m12) / s, (m02 - m20) / s, (m10 - m01) / s};
    } else if (m00 > m11 && m00 > m22) {
        float s = std::sqrt(1.0f + m00 - m11 - m22) * 2;
        q = {(m21 - m12) / s, 0.25f * s, (m01 + m10) / s, (m02 + m20) / s};
    } else if (m11 > m22) {
        float s = std::sqrt(1.0f + m11 - m00 - m22) * 2;
        q = {(m02 - m20) / s, (m01 + m10) / s, 0.25f * s, (m12 + m21) / s};
    } else {
        float s = std::sqrt(1.0f + m22 - m00 - m11) * 2;
        q = {(m10 - m01) / s, (m02 + m20) / s, (m12 + m21) / s, 0.25f * s};
    }
    return q;
}

// Rotation whose -Z axis points along `forward` and whose +Y is as close to `up` as possible
// (the OpenXR convention for aim poses and joints).
inline Quat look_rotation(Vec3 forward, Vec3 up) {
    Vec3 z = normalize(-forward, {0, 0, 1});
    Vec3 x = cross(up, z);
    if (length(x) < 1e-5f) x = cross(Vec3{0, 0, 1}, z);  // forward parallel to up
    if (length(x) < 1e-5f) x = {1, 0, 0};
    x = normalize(x);
    Vec3 y = cross(z, x);
    return quat_from_basis(x, y, z);
}

inline Quat conjugate(Quat q) { return {q.w, -q.x, -q.y, -q.z}; }

struct Pose {
    Vec3 position;
    Quat orientation;
};

// a_from_c = a_from_b * b_from_c
inline Pose operator*(const Pose& a, const Pose& b) {
    return {a.position + rotate(a.orientation, b.position), a.orientation * b.orientation};
}
inline Pose inverse(const Pose& p) {
    Quat r = conjugate(p.orientation);
    return {rotate(r, -p.position), r};
}
inline Vec3 transform(const Pose& p, Vec3 v) { return p.position + rotate(p.orientation, v); }

}  // namespace fht
