// Rigid poses for the hand controllers: a quaternion (w, x, y, z) and a position, composed the way
// OpenVR's are (a ∘ b: b's frame given in a's). Doubles only: libm's float functions are newer
// than the SteamOS host's glibc (pointer/driver/build.sh). Header-only, no OpenVR.
#pragma once

#include "../../common/vec3.h"

#include <cmath>

namespace fthand {

using md::Vec3;

struct Quat {
    double w = 1, x = 0, y = 0, z = 0;
};

inline Quat operator*(const Quat &a, const Quat &b) {
    return {a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z, a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
            a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x, a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w};
}
inline Quat Conj(const Quat &q) { return {q.w, -q.x, -q.y, -q.z}; }
inline Quat Normalized(const Quat &q) {
    const double n = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
    return n > 0 ? Quat{q.w / n, q.x / n, q.y / n, q.z / n} : Quat{};
}
inline Vec3 Rotate(const Quat &q, Vec3 v) {
    const Vec3 u{q.x, q.y, q.z};
    const Vec3 t = md::Cross(u, v) * 2.0;
    return v + t * q.w + md::Cross(u, t);
}
// A rotation of `deg` degrees about a unit axis.
inline Quat AxisAngle(Vec3 axis, double deg) {
    const double h = deg * M_PI / 360.0, s = std::sin(h);
    return {std::cos(h), axis.x * s, axis.y * s, axis.z * s};
}
// The rotation whose columns are the basis vectors (x, y, z orthonormal, right-handed).
inline Quat FromBasis(const md::Basis &b) {
    double q[4];
    md::BasisQuat(b, q);
    return Normalized({q[0], q[1], q[2], q[3]});
}

struct Pose {
    Vec3 p;
    Quat q;
};

inline Vec3 Apply(const Pose &a, Vec3 v) { return Rotate(a.q, v) + a.p; }
inline Pose operator*(const Pose &a, const Pose &b) { return {Apply(a, b.p), Normalized(a.q * b.q)}; }
inline Pose Inverse(const Pose &a) {
    const Quat c = Conj(a.q);
    return {Rotate(c, a.p * -1.0), c};
}

}  // namespace fthand
