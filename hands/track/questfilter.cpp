#include "questfilter.h"

#include <algorithm>
#include <cmath>

using quest::Mat4;

namespace {

// the One Euro filter's smoothing factor for CUTOFF Hz over DT s
double alpha(double cutoff, double dt) { return 1 / (1 + 1 / (2 * M_PI * cutoff * dt)); }

// a 3x3 rotation <-> a unit quaternion (w x y z)
void to_quat(const double R[3][3], double q[4]) {
    const double tr = R[0][0] + R[1][1] + R[2][2];
    if (tr > 0) {
        const double s = std::sqrt(tr + 1) * 2;
        q[0] = s / 4, q[1] = (R[2][1] - R[1][2]) / s, q[2] = (R[0][2] - R[2][0]) / s, q[3] = (R[1][0] - R[0][1]) / s;
    } else if (R[0][0] > R[1][1] && R[0][0] > R[2][2]) {
        const double s = std::sqrt(1 + R[0][0] - R[1][1] - R[2][2]) * 2;
        q[0] = (R[2][1] - R[1][2]) / s, q[1] = s / 4, q[2] = (R[0][1] + R[1][0]) / s, q[3] = (R[0][2] + R[2][0]) / s;
    } else if (R[1][1] > R[2][2]) {
        const double s = std::sqrt(1 + R[1][1] - R[0][0] - R[2][2]) * 2;
        q[0] = (R[0][2] - R[2][0]) / s, q[1] = (R[0][1] + R[1][0]) / s, q[2] = s / 4, q[3] = (R[1][2] + R[2][1]) / s;
    } else {
        const double s = std::sqrt(1 + R[2][2] - R[0][0] - R[1][1]) * 2;
        q[0] = (R[1][0] - R[0][1]) / s, q[1] = (R[0][2] + R[2][0]) / s, q[2] = (R[1][2] + R[2][1]) / s, q[3] = s / 4;
    }
    const double n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    for (int i = 0; i < 4; ++i) q[i] /= n;
}

void to_matrix(const double q[4], double R[3][3]) {
    const double w = q[0], x = q[1], y = q[2], z = q[3];
    R[0][0] = 1 - 2 * (y * y + z * z), R[0][1] = 2 * (x * y - w * z), R[0][2] = 2 * (x * z + w * y);
    R[1][0] = 2 * (x * y + w * z), R[1][1] = 1 - 2 * (x * x + z * z), R[1][2] = 2 * (y * z - w * x);
    R[2][0] = 2 * (x * z - w * y), R[2][1] = 2 * (y * z + w * x), R[2][2] = 1 - 2 * (x * x + y * y);
}

// the rotation vector (rad, about the frame's axes) taking unit quaternion A to B: B = D A
V3 turn_between(const double a[4], const double b[4]) {
    // D = B conj(A)
    const double aw = a[0], ax = -a[1], ay = -a[2], az = -a[3];
    double d[4] = {b[0] * aw - b[1] * ax - b[2] * ay - b[3] * az, b[0] * ax + b[1] * aw + b[2] * az - b[3] * ay,
                   b[0] * ay - b[1] * az + b[2] * aw + b[3] * ax, b[0] * az + b[1] * ay - b[2] * ax + b[3] * aw};
    if (d[0] < 0)
        for (double &c : d) c = -c;
    const double s = std::sqrt(d[1] * d[1] + d[2] * d[2] + d[3] * d[3]);
    if (s < 1e-12) return {0, 0, 0};
    const double angle = 2 * std::atan2(s, d[0]);
    return {d[1] / s * angle, d[2] / s * angle, d[3] / s * angle};
}

// A turned by the rotation vector W: exp(W) A
void turn(double a[4], V3 w) {
    const double angle = norm(w);
    if (angle < 1e-12) return;
    const double s = std::sin(angle / 2) / angle, d[4] = {std::cos(angle / 2), w[0] * s, w[1] * s, w[2] * s};
    const double r[4] = {d[0] * a[0] - d[1] * a[1] - d[2] * a[2] - d[3] * a[3], d[0] * a[1] + d[1] * a[0] + d[2] * a[3] - d[3] * a[2],
                         d[0] * a[2] - d[1] * a[3] + d[2] * a[0] + d[3] * a[1], d[0] * a[3] + d[1] * a[2] - d[2] * a[1] + d[3] * a[0]};
    const double n = std::sqrt(r[0] * r[0] + r[1] * r[1] + r[2] * r[2] + r[3] * r[3]);
    for (int i = 0; i < 4; ++i) a[i] = r[i] / n;
}

// a wrist transform's rotation without its mirror (a right hand's): R = A diag(-1, 1, 1) when A mirrors
bool unmirror(const Mat4 &m, double R[3][3]) {
    const bool mirrored = m.det3() < 0;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) R[i][j] = m.m[i][j] * (mirrored && j == 0 ? -1 : 1);
    return mirrored;
}

V3 cross(V3 a, V3 b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }

// The model's landmarks (its order, questgeom.h) a digit's sigma is the mean of: its tip and its joints; then the
// wrist's.
const int kDigitLandmarks[5][4] = {{0, 6, 7, -1}, {1, 8, 9, 10}, {2, 11, 12, 13}, {3, 14, 15, 16}, {4, 17, 18, 19}};

}  // namespace

V3 QuestFilter::velocity_at(V3 p) const {
    const V3 r = {p[0] - out_.wrist.m[0][3], p[1] - out_.wrist.m[1][3], p[2] - out_.wrist.m[2][3]};
    return vel_ + cross(angvel_, r);
}

const QuestFilter::Pose &QuestFilter::step(double t_s, const Pose &raw, const float *sigma) {
    double R[3][3];
    const bool mirrored = unmirror(raw.wrist, R);
    double q[4];
    to_quat(R, q);
    const double dt = t_s - t_;
    if (!have_ || dt <= 0 || dt > p_.gap_s) {
        out_ = raw, t_ = t_s, have_ = true;
        std::copy(q, q + 4, rot_);
        vel_ = angvel_ = {0, 0, 0};
        std::fill(rate_, rate_ + 20, 0.0);
        return out_;
    }
    t_ = t_s;
    // how far the sigmas scale a cutoff: sigma_ref / sigma, within sigma_k
    auto confidence = [&](const int *idx, int n) {
        if (!sigma || p_.sigma_ref <= 0) return 1.0;
        double s = 0;
        int k = 0;
        for (int i = 0; i < n; ++i)
            if (idx[i] >= 0) s += sigma[idx[i]], ++k;
        s = k ? s / k : 0;
        return s > 0 ? std::clamp(p_.sigma_ref / s, p_.sigma_k[0], p_.sigma_k[1]) : p_.sigma_k[1];
    };
    const int wrist_idx[1] = {5};
    const double kw = confidence(wrist_idx, 1);
    const double ad = alpha(p_.d_cutoff, dt);

    // the wrist's position
    V3 pos{raw.wrist.m[0][3], raw.wrist.m[1][3], raw.wrist.m[2][3]}, was{out_.wrist.m[0][3], out_.wrist.m[1][3], out_.wrist.m[2][3]};
    vel_ = vel_ + ((pos - was) * (1 / dt) - vel_) * ad;
    const double ap = alpha(kw * (p_.pos_min + p_.pos_beta * norm(vel_)), dt);
    const V3 at = was + (pos - was) * ap;

    // its rotation
    const V3 turned = turn_between(rot_, q);
    angvel_ = angvel_ + (turned * (1 / dt) - angvel_) * ad;
    const double ar = alpha(kw * (p_.rot_min + p_.rot_beta * norm(angvel_)), dt);
    turn(rot_, turned * ar);

    // each digit's angles, one cutoff a digit from the fastest of them
    for (int d = 0; d < 5; ++d) {
        double fastest = 0;
        for (int j = 4 * d; j < 4 * d + 4; ++j) {
            rate_[j] += ((raw.angles[size_t(j)] - out_.angles[size_t(j)]) / dt - rate_[j]) * ad;
            fastest = std::max(fastest, std::fabs(rate_[j]));
        }
        const double a = alpha(confidence(kDigitLandmarks[d], 4) * (p_.ang_min + p_.ang_beta * fastest), dt);
        for (int j = 4 * d; j < 4 * d + 4; ++j)
            out_.angles[size_t(j)] += float((raw.angles[size_t(j)] - out_.angles[size_t(j)]) * a);
    }
    for (size_t j = 20; j < out_.angles.size(); ++j) out_.angles[j] = raw.angles[j];

    double F[3][3];
    to_matrix(rot_, F);
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) out_.wrist.m[i][j] = F[i][j] * (mirrored && j == 0 ? -1 : 1);
        out_.wrist.m[i][3] = at[i];
    }
    return out_;
}
