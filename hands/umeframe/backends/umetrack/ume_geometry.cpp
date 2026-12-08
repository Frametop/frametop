#include "backends/umetrack/ume_geometry.h"

#include <algorithm>
#include <cmath>

#include "common/json.h"

namespace fht::umetrack {

// ---------------------------------------------------------------- Mat4

Mat4 Mat4::from_pose(const Pose& p) {
    Mat4 r;
    Vec3 cx = fht::rotate(p.orientation, {1, 0, 0}), cy = fht::rotate(p.orientation, {0, 1, 0}),
         cz = fht::rotate(p.orientation, {0, 0, 1});
    double cols[3][3] = {{cx.x, cx.y, cx.z}, {cy.x, cy.y, cy.z}, {cz.x, cz.y, cz.z}};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) r.m[i][j] = cols[j][i];
    r.m[0][3] = p.position.x;
    r.m[1][3] = p.position.y;
    r.m[2][3] = p.position.z;
    return r;
}

Mat4 Mat4::scale(double sx, double sy, double sz) {
    Mat4 r;
    r.m[0][0] = sx;
    r.m[1][1] = sy;
    r.m[2][2] = sz;
    return r;
}

Vec3 Mat4::apply(Vec3 p) const {
    double v[3] = {p.x, p.y, p.z}, o[3];
    for (int i = 0; i < 3; ++i) o[i] = m[i][0] * v[0] + m[i][1] * v[1] + m[i][2] * v[2] + m[i][3];
    return {float(o[0]), float(o[1]), float(o[2])};
}

Vec3 Mat4::rotate(Vec3 p) const {
    double v[3] = {p.x, p.y, p.z}, o[3];
    for (int i = 0; i < 3; ++i) o[i] = m[i][0] * v[0] + m[i][1] * v[1] + m[i][2] * v[2];
    return {float(o[0]), float(o[1]), float(o[2])};
}

double Mat4::det3() const {
    return m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
           m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
}

Mat4 Mat4::inverse() const {
    Mat4 r;
    double d = det3();
    if (std::fabs(d) < 1e-15) return r;
    double inv[3][3];
    inv[0][0] = (m[1][1] * m[2][2] - m[1][2] * m[2][1]) / d;
    inv[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) / d;
    inv[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) / d;
    inv[1][0] = (m[1][2] * m[2][0] - m[1][0] * m[2][2]) / d;
    inv[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) / d;
    inv[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) / d;
    inv[2][0] = (m[1][0] * m[2][1] - m[1][1] * m[2][0]) / d;
    inv[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) / d;
    inv[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) / d;
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) r.m[i][j] = inv[i][j];
        r.m[i][3] = -(inv[i][0] * m[0][3] + inv[i][1] * m[1][3] + inv[i][2] * m[2][3]);
    }
    return r;
}

void Mat4::to_floats(float* out) const {
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) out[i * 4 + j] = static_cast<float>(m[i][j]);
}

Mat4 operator*(const Mat4& a, const Mat4& b) {
    Mat4 r;
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) {
            double s = 0;
            for (int k = 0; k < 4; ++k) s += a.m[i][k] * b.m[k][j];
            r.m[i][j] = s;
        }
    return r;
}

namespace {

// Rotation matrix (row-major 3x3) for axis * angle (Rodrigues).
void axis_angle(Vec3 axis, double angle, double R[3][3]) {
    double x = axis.x, y = axis.y, z = axis.z;
    double n = std::sqrt(x * x + y * y + z * z);
    double th = n * angle;
    if (n < 1e-12 || std::fabs(th) < 1e-12) {
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) R[i][j] = i == j;
        return;
    }
    x /= n, y /= n, z /= n;
    double c = std::cos(th), s = std::sin(th), t = 1 - c;
    R[0][0] = t * x * x + c, R[0][1] = t * x * y - s * z, R[0][2] = t * x * z + s * y;
    R[1][0] = t * x * y + s * z, R[1][1] = t * y * y + c, R[1][2] = t * y * z - s * x;
    R[2][0] = t * x * z - s * y, R[2][1] = t * y * z + s * x, R[2][2] = t * z * z + c;
}

Vec3 to_vec3(const json::Value& v) {
    return {float(v[0].number()), float(v[1].number()), float(v[2].number())};
}

}  // namespace

Mat4 procrustes(const Vec3* from, const Vec3* to, int n) {
    Mat4 out;
    if (n <= 0) return out;
    double ca[3] = {0, 0, 0}, cb[3] = {0, 0, 0};
    for (int i = 0; i < n; ++i) {
        ca[0] += from[i].x, ca[1] += from[i].y, ca[2] += from[i].z;
        cb[0] += to[i].x, cb[1] += to[i].y, cb[2] += to[i].z;
    }
    for (int k = 0; k < 3; ++k) ca[k] /= n, cb[k] /= n;
    double S[3][3] = {};
    for (int i = 0; i < n; ++i) {
        double p[3] = {from[i].x - ca[0], from[i].y - ca[1], from[i].z - ca[2]};
        double q[3] = {to[i].x - cb[0], to[i].y - cb[1], to[i].z - cb[2]};
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) S[r][c] += p[r] * q[c];
    }
    double xx = S[0][0], xy = S[0][1], xz = S[0][2], yx = S[1][0], yy = S[1][1], yz = S[1][2], zx = S[2][0],
           zy = S[2][1], zz = S[2][2];
    double N[4][4] = {{xx + yy + zz, yz - zy, zx - xz, xy - yx},
                      {yz - zy, xx - yy - zz, xy + yx, zx + xz},
                      {zx - xz, xy + yx, -xx + yy - zz, yz + zy},
                      {xy - yx, zx + xz, yz + zy, -xx - yy + zz}};
    double shift = 0;
    for (auto& row : N)
        for (double v : row) shift += std::fabs(v);
    for (int i = 0; i < 4; ++i) N[i][i] += shift;
    double q[4] = {1, 0, 0, 0};
    for (int it = 0; it < 200; ++it) {
        double nq[4] = {};
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c) nq[r] += N[r][c] * q[c];
        double len = std::sqrt(nq[0] * nq[0] + nq[1] * nq[1] + nq[2] * nq[2] + nq[3] * nq[3]);
        if (len < 1e-300) break;
        for (int r = 0; r < 4; ++r) q[r] = nq[r] / len;
    }
    double w = q[0], x = q[1], y = q[2], z = q[3];
    double R[3][3] = {{1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y)},
                      {2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x)},
                      {2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y)}};
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) out.m[i][j] = R[i][j];
        out.m[i][3] = cb[i] - (R[i][0] * ca[0] + R[i][1] * ca[1] + R[i][2] * ca[2]);
    }
    return out;
}

// ---------------------------------------------------------------- Skeleton

bool HandSkeleton::load(const std::string& path, std::string& error) {
    json::Value v;
    if (!json::parse_file(path, v, error)) return false;
    auto ax = v["joint_rotation_axes"], rp = v["joint_rest_positions"], lr = v["landmark_rest_positions"],
         bi = v["landmark_rest_bone_indices"], bw = v["landmark_rest_bone_weights"], jl = v["joint_limits"],
         wr = v["wrist_rigid_points"];
    if (ax.size() != kJoints || rp.size() != kJoints || lr.size() != kLandmarks || bi.size() != kLandmarks ||
        bw.size() != kLandmarks || jl.size() != kJoints || wr.size() != 7) {
        error = path + ": not a UmeTrack hand model (expected 22 joints, 21 landmarks, 7 wrist points)";
        return false;
    }
    for (int j = 0; j < kJoints; ++j) {
        axes[j] = to_vec3(ax[j]);
        rest[j] = to_vec3(rp[j]);
        limits[j] = {float(jl[j][0].number()), float(jl[j][1].number())};
    }
    for (int i = 0; i < kLandmarks; ++i) {
        landmark_rest[i] = to_vec3(lr[i]);
        for (int k = 0; k < 3; ++k) {
            bone_index[i][k] = k < static_cast<int>(bi[i].size()) ? int(bi[i][k].number()) : 0;
            bone_weight[i][k] = k < static_cast<int>(bw[i].size()) ? float(bw[i][k].number()) : 0.0f;
        }
    }
    for (int i = 0; i < 7; ++i) wrist_rigid_points[i] = to_vec3(wr[i]);
    return true;
}

HandSkeleton HandSkeleton::scaled(float s) const {
    HandSkeleton r = *this;
    for (auto& p : r.rest) p = p * s;
    for (auto& p : r.landmark_rest) p = p * s;
    r.scale = scale * s;
    return r;
}

HandSkeleton HandSkeleton::with_digits(const std::array<float, 5>& k) const {
    HandSkeleton r = *this;
    for (int d = 0; d < 5; ++d) {
        if (k[d] == 1.0f) continue;
        const Vec3 base = rest[4 * d];
        for (int j = 4 * d + 1; j < 4 * d + 4; ++j) r.rest[j] = base + (rest[j] - base) * k[d];
        // Landmarks carried only by this digit's bones (frames 2 + 3d .. 4 + 3d).
        for (int i = 0; i < kLandmarks; ++i) {
            bool mine = false, other = false;
            for (int b = 0; b < 3; ++b) {
                if (bone_weight[i][b] == 0) continue;
                (bone_index[i][b] >= 2 + 3 * d && bone_index[i][b] <= 4 + 3 * d ? mine : other) = true;
            }
            if (mine && !other) r.landmark_rest[i] = base + (landmark_rest[i] - base) * k[d];
        }
    }
    return r;
}

std::array<float, kJoints> HandSkeleton::neutral_angles() const {
    std::array<float, kJoints> a{};
    for (int j = 0; j < kJoints; ++j) a[j] = 0.5f * (limits[j][0] + limits[j][1]);
    return a;
}

std::array<Vec3, kLandmarks> HandSkeleton::skin(const std::array<float, kJoints>& angles, const Mat4& wrist) const {
    // Local joint transforms: rotate about the joint's rest position.
    Mat4 local[20];
    for (int j = 0; j < 20; ++j) {
        double R[3][3];
        axis_angle(axes[j], angles[j], R);
        double p[3] = {rest[j].x, rest[j].y, rest[j].z};
        for (int i = 0; i < 3; ++i) {
            for (int k = 0; k < 3; ++k) local[j].m[i][k] = R[i][k];
            local[j].m[i][3] = p[i] - (R[i][0] * p[0] + R[i][1] * p[1] + R[i][2] * p[2]);
        }
    }
    // 17 bone frames: root, wrist, then 3 per digit (after its 2nd, 3rd and 4th joint).
    Mat4 frames[17];
    frames[0] = wrist;
    frames[1] = wrist;
    for (int f = 0; f < 5; ++f) {
        Mat4 m1 = wrist * local[4 * f];
        Mat4 m2 = m1 * local[4 * f + 1];
        Mat4 m3 = m2 * local[4 * f + 2];
        Mat4 m4 = m3 * local[4 * f + 3];
        frames[2 + 3 * f] = m2;
        frames[3 + 3 * f] = m3;
        frames[4 + 3 * f] = m4;
    }
    std::array<Vec3, kLandmarks> out{};
    for (int i = 0; i < kLandmarks; ++i) {
        // Same as their scatter: one weight per bone, the last non-zero entry for a bone wins.
        float w[17] = {};
        for (int k = 0; k < 3; ++k)
            if (bone_weight[i][k] != 0 && bone_index[i][k] >= 0 && bone_index[i][k] < 17) w[bone_index[i][k]] = bone_weight[i][k];
        Vec3 p{};
        for (int b = 0; b < 17; ++b)
            if (w[b] != 0) p = p + frames[b].apply(landmark_rest[i]) * w[b];
        out[i] = p;
    }
    return out;
}

std::array<Vec3, kLandmarks> to_mediapipe_order(const std::array<Vec3, kLandmarks>& u, Vec3 thumb_base) {
    return {u[5], thumb_base, u[6], u[7], u[0],  u[8],  u[9],  u[10], u[1],  u[11], u[12],
            u[13], u[2],      u[14], u[15], u[16], u[3], u[17], u[18], u[19], u[4]};
}

Mat4 wrist_from_mediapipe(const HandSkeleton& skel, const std::array<Vec3, kLandmarks>& mp, bool right) {
    std::array<float, kJoints> zero{};
    auto open = skel.skin(zero, Mat4{});
    // Wrist and the four finger bases: the palm, which doesn't bend.
    Vec3 src[5] = {open[5], open[8], open[11], open[14], open[17]};
    Vec3 dst[5] = {mp[0], mp[5], mp[9], mp[13], mp[17]};
    if (!right) return procrustes(src, dst, 5);
    for (auto& p : dst) p.x = -p.x;  // fit the left skeleton to the mirrored right hand, then mirror back
    return Mat4::scale(-1, 1, 1) * procrustes(src, dst, 5);
}

// ---------------------------------------------------------------- Crops

int visible_points(const SourceCamera& cam, const Vec3* points, int n) {
    Mat4 cam_from_head = cam.head_from_camera.inverse();
    int count = 0;
    for (int i = 0; i < n; ++i) {
        Vec3 p = cam_from_head.apply(points[i]);
        double u, v;
        if (p.z > 0 && cam.kb4.project(p, u, v) && u >= 0 && v >= 0 && u <= cam.width - 1 && v <= cam.height - 1) ++count;
    }
    return count;
}

bool make_crop(const SourceCamera& cam, const Vec3* points, int n, bool mirror, Vec3 up, float focal_multiplier,
               CropCamera& out) {
    if (n <= 0) return false;
    Vec3 lo = points[0], hi = points[0];
    for (int i = 1; i < n; ++i) {
        lo = {std::min(lo.x, points[i].x), std::min(lo.y, points[i].y), std::min(lo.z, points[i].z)};
        hi = {std::max(hi.x, points[i].x), std::max(hi.y, points[i].y), std::max(hi.z, points[i].z)};
    }
    Vec3 center = (lo + hi) * 0.5f;
    const Mat4& e2w0 = cam.head_from_camera;
    Vec3 dir = normalize(e2w0.inverse().apply(center), {0, 0, 1});
    // Smallest rotation taking +z to `dir` (their from_two_vectors).
    double a[3] = {0, 0, 1}, b[3] = {dir.x, dir.y, dir.z};
    double v[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
    double s2 = v[0] * v[0] + v[1] * v[1] + v[2] * v[2], c = b[2];
    double K[3][3] = {{0, -v[2], v[1]}, {v[2], 0, -v[0]}, {-v[1], v[0], 0}};
    double D[3][3];
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) {
            double kk = 0;
            for (int k = 0; k < 3; ++k) kk += K[i][k] * K[k][j];
            D[i][j] = (i == j) + K[i][j] + kk * (1 - c) / std::max(s2, 1e-15);
        }
    Mat4 e2w = e2w0;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) {
            double s = 0;
            for (int k = 0; k < 3; ++k) s += e2w0.m[i][k] * D[k][j];
            e2w.m[i][j] = s;
        }
    // Roll about the new z so `up` points up (-y) in the crop.
    Mat4 w2e_r = e2w.inverse();
    Vec3 u = w2e_r.rotate(up);
    double th = std::atan2(u.x, -u.y), ct = std::cos(th), st = std::sin(th);
    Mat4 rz;
    rz.m[0][0] = ct, rz.m[0][1] = -st, rz.m[1][0] = st, rz.m[1][1] = ct;
    Mat4 m = e2w;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) {
            double s = 0;
            for (int k = 0; k < 3; ++k) s += e2w.m[i][k] * rz.m[k][j];
            m.m[i][j] = s;
        }
    Mat4 w2e = m.inverse();
    if (mirror) w2e = Mat4::scale(-1, 1, 1) * w2e;
    // Focal so every point fits.
    double ndc = 0;
    for (int i = 0; i < n; ++i) {
        Vec3 p = w2e.apply(points[i]);
        if (p.z < 1e-4) return false;
        ndc = std::max({ndc, double(std::fabs(p.x / p.z)), double(std::fabs(p.y / p.z))});
    }
    out.c = (kCropSize - 1) / 2.0;
    if (ndc <= 0) return false;
    double f = out.c / ndc;
    if (f < 5) return false;
    out.f = f * focal_multiplier;
    out.world_to_eye = w2e;
    out.source = cam.index;
    return true;
}

void warp_crop(const SourceCamera& cam, const CropCamera& crop, const uint8_t* image, int stride, float* out) {
    Mat4 cam_from_eye = cam.head_from_camera.inverse() * crop.world_to_eye.inverse();
    for (int y = 0; y < kCropSize; ++y) {
        for (int x = 0; x < kCropSize; ++x) {
            Vec3 ray{float((x - crop.c) / crop.f), float((y - crop.c) / crop.f), 1.0f};
            Vec3 p = cam_from_eye.rotate(ray);
            float value = 0;
            double u, v;
            if (p.z > 0 && cam.kb4.project(p, u, v) && u >= 0 && v >= 0 && u < cam.width - 1 && v < cam.height - 1) {
                int x0 = static_cast<int>(u), y0 = static_cast<int>(v);
                float fx = float(u - x0), fy = float(v - y0);
                const uint8_t* r0 = image + static_cast<size_t>(y0) * stride + x0;
                const uint8_t* r1 = r0 + stride;
                value = ((r0[0] * (1 - fx) + r0[1] * fx) * (1 - fy) + (r1[0] * (1 - fx) + r1[1] * fx) * fy) / 255.0f;
            }
            out[y * kCropSize + x] = value;
        }
    }
}

}  // namespace fht::umetrack
