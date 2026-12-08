// Capture-time HMD pose helpers shared by readers of the hands file (screens/handcut.cpp,
// pointer/helper/handsin.h): turning fh_hands_v3_t::src (FH_HEAD_VALID) into a 3x4 pose matrix,
// and interpolating (translation lerp + quaternion slerp) across an OpenVR pose history when the
// producer leaves FH_HEAD_VALID clear. Header-only and free of OpenVR: works on any 3x4 row-major
// matrix type with `float m[3][4]` (handcut::Mat, vr::HmdMatrix34_t).
#pragma once

#include "fh_hands.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace fhhead {

// Unit quaternion (x, y, z, w) + translation -> 3x4 row-major pose matrix.
template <class Mat>
inline void QuatToMat(const double q[4], const double p[3], Mat &out) {
    const double n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    const double s = n > 1e-12 ? 1.0 / n : 0.0;
    const double x = q[0] * s, y = q[1] * s, z = q[2] * s, w = n > 1e-12 ? q[3] * s : 1.0;
    out.m[0][0] = float(1 - 2 * (y * y + z * z)), out.m[0][1] = float(2 * (x * y - z * w)), out.m[0][2] = float(2 * (x * z + y * w));
    out.m[1][0] = float(2 * (x * y + z * w)), out.m[1][1] = float(1 - 2 * (x * x + z * z)), out.m[1][2] = float(2 * (y * z - x * w));
    out.m[2][0] = float(2 * (x * z - y * w)), out.m[2][1] = float(2 * (y * z + x * w)), out.m[2][2] = float(1 - 2 * (x * x + y * y));
    out.m[0][3] = float(p[0]), out.m[1][3] = float(p[1]), out.m[2][3] = float(p[2]);
}

// Upper-left 3x3 rotation of a 3x4 pose matrix -> unit quaternion (x, y, z, w).
template <class Mat>
inline void MatToQuat(const Mat &m, double q[4]) {
    const double tr = double(m.m[0][0]) + m.m[1][1] + m.m[2][2];
    if (tr > 0) {
        const double s = std::sqrt(tr + 1.0) * 2.0;
        q[3] = 0.25 * s;
        q[0] = (m.m[2][1] - m.m[1][2]) / s;
        q[1] = (m.m[0][2] - m.m[2][0]) / s;
        q[2] = (m.m[1][0] - m.m[0][1]) / s;
    } else if (m.m[0][0] > m.m[1][1] && m.m[0][0] > m.m[2][2]) {
        const double s = std::sqrt(1.0 + m.m[0][0] - m.m[1][1] - m.m[2][2]) * 2.0;
        q[3] = (m.m[2][1] - m.m[1][2]) / s;
        q[0] = 0.25 * s;
        q[1] = (m.m[0][1] + m.m[1][0]) / s;
        q[2] = (m.m[0][2] + m.m[2][0]) / s;
    } else if (m.m[1][1] > m.m[2][2]) {
        const double s = std::sqrt(1.0 + m.m[1][1] - m.m[0][0] - m.m[2][2]) * 2.0;
        q[3] = (m.m[0][2] - m.m[2][0]) / s;
        q[0] = (m.m[0][1] + m.m[1][0]) / s;
        q[1] = 0.25 * s;
        q[2] = (m.m[1][2] + m.m[2][1]) / s;
    } else {
        const double s = std::sqrt(1.0 + m.m[2][2] - m.m[0][0] - m.m[1][1]) * 2.0;
        q[3] = (m.m[1][0] - m.m[0][1]) / s;
        q[0] = (m.m[0][2] + m.m[2][0]) / s;
        q[1] = (m.m[1][2] + m.m[2][1]) / s;
        q[2] = 0.25 * s;
    }
    const double n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (n > 1e-12)
        for (int i = 0; i < 4; ++i) q[i] /= n;
    else
        q[0] = q[1] = q[2] = 0, q[3] = 1;
}

// Producer-supplied capture-time HMD pose (fh_hands_v3_t::src). True only when FH_HEAD_VALID is
// set, the pose is in OpenVR's Standing universe, and all components are finite.
template <class Mat>
inline bool FromSrc(const fh_hands_src_t &src, Mat &out) {
    if (!(src.head_flags & FH_HEAD_VALID) || src.head_space != FH_SPACE_STANDING) return false;
    for (int i = 0; i < 3; ++i)
        if (!std::isfinite(src.head_p[i]) || std::fabs(src.head_p[i]) > 100.0f) return false;
    for (int i = 0; i < 4; ++i)
        if (!std::isfinite(src.head_q[i])) return false;
    const double q[4] = {src.head_q[0], src.head_q[1], src.head_q[2], src.head_q[3]};
    const double n2 = q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3];
    if (n2 < 1e-12) return false;
    const double p[3] = {src.head_p[0], src.head_p[1], src.head_p[2]};
    QuatToMat(q, p, out);
    return true;
}

// Rigid-pose interpolation between `a` and `b` at u in [0, 1] (translation lerp + shortest-arc slerp).
template <class Mat>
inline Mat Lerp(const Mat &a, const Mat &b, double u) {
    const double t = std::clamp(u, 0.0, 1.0);
    double qa[4], qb[4], q[4];
    MatToQuat(a, qa), MatToQuat(b, qb);
    double d = qa[0] * qb[0] + qa[1] * qb[1] + qa[2] * qb[2] + qa[3] * qb[3];
    if (d < 0) {
        d = -d;
        for (int i = 0; i < 4; ++i) qb[i] = -qb[i];
    }
    if (d > 0.9995) {
        for (int i = 0; i < 4; ++i) q[i] = qa[i] + (qb[i] - qa[i]) * t;
    } else {
        const double th = std::acos(std::clamp(d, -1.0, 1.0));
        const double s = std::sin(th);
        const double wa = std::sin((1 - t) * th) / s, wb = std::sin(t * th) / s;
        for (int i = 0; i < 4; ++i) q[i] = qa[i] * wa + qb[i] * wb;
    }
    const double p[3] = {
        a.m[0][3] + (b.m[0][3] - a.m[0][3]) * t,
        a.m[1][3] + (b.m[1][3] - a.m[1][3]) * t,
        a.m[2][3] + (b.m[2][3] - a.m[2][3]) * t,
    };
    Mat out{};
    QuatToMat(q, p, out);
    return out;
}

// Interpolate a pose at timestamp `ns` from a container of timestamped poses, clamping at the ends.
template <class Container, class GetNs, class GetMat, class Mat>
inline bool At(const Container &history, int64_t ns, GetNs getNs, GetMat getMat, Mat &out) {
    if (history.empty()) return false;
    const decltype(&(*history.begin())) lo = nullptr, hi = nullptr;
    auto loPtr = lo;
    auto hiPtr = hi;
    int64_t loNs = 0, hiNs = 0;
    for (const auto &e : history) {
        const int64_t t = getNs(e);
        if (t <= ns && (!loPtr || t >= loNs)) loPtr = &e, loNs = t;
        if (t >= ns && (!hiPtr || t <= hiNs)) hiPtr = &e, hiNs = t;
    }
    if (!loPtr) {
        out = getMat(*hiPtr);
        return true;
    }
    if (!hiPtr || loPtr == hiPtr || hiNs <= loNs) {
        out = getMat(*loPtr);
        return true;
    }
    out = Lerp(getMat(*loPtr), getMat(*hiPtr), double(ns - loNs) / double(hiNs - loNs));
    return true;
}

}  // namespace fhhead
