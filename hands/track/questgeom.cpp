#include "questgeom.h"

#include <json/json.h>

#include <algorithm>
#include <cmath>
#include <fstream>

namespace quest {

Mat4 Mat4::scale(double sx, double sy, double sz) {
    Mat4 r;
    r.m[0][0] = sx, r.m[1][1] = sy, r.m[2][2] = sz;
    return r;
}

V3 Mat4::apply(V3 p) const {
    V3 o;
    for (int i = 0; i < 3; ++i) o[i] = m[i][0] * p[0] + m[i][1] * p[1] + m[i][2] * p[2] + m[i][3];
    return o;
}

V3 Mat4::rotate(V3 p) const {
    V3 o;
    for (int i = 0; i < 3; ++i) o[i] = m[i][0] * p[0] + m[i][1] * p[1] + m[i][2] * p[2];
    return o;
}

double Mat4::det3() const {
    return m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
           m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
}

Mat4 Mat4::inverse() const {
    Mat4 r;
    const double d = det3();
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

void Mat4::to_floats(float *out) const {
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) out[i * 4 + j] = float(m[i][j]);
}

Mat4 operator*(const Mat4 &a, const Mat4 &b) {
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

// Rotation (row-major 3x3) by ANGLE about AXIS (Rodrigues; the axis's length multiplies the angle, as theirs).
void axis_angle(V3 axis, double angle, double R[3][3]) {
    const double n = norm(axis), th = n * angle;
    if (n < 1e-12 || std::fabs(th) < 1e-12) {
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) R[i][j] = i == j;
        return;
    }
    const double x = axis[0] / n, y = axis[1] / n, z = axis[2] / n;
    const double c = std::cos(th), s = std::sin(th), t = 1 - c;
    R[0][0] = t * x * x + c, R[0][1] = t * x * y - s * z, R[0][2] = t * x * z + s * y;
    R[1][0] = t * x * y + s * z, R[1][1] = t * y * y + c, R[1][2] = t * y * z - s * x;
    R[2][0] = t * x * z - s * y, R[2][1] = t * y * z + s * x, R[2][2] = t * z * z + c;
}

// A symmetric 4x4 matrix's eigenvector with the largest eigenvalue (unit length), by cyclic Jacobi
// rotations. A is destroyed.
void largest_eigenvector(double A[4][4], double out[4]) {
    double V[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
    for (int sweep = 0; sweep < 50; ++sweep) {
        double off = 0, scale = 0;
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j) (i == j ? scale : off) += A[i][j] * A[i][j];
        if (off <= 1e-30 * (scale + 1e-300)) break;
        for (int p = 0; p < 3; ++p)
            for (int r = p + 1; r < 4; ++r) {
                if (std::fabs(A[p][r]) < 1e-300) continue;
                const double theta = (A[r][r] - A[p][p]) / (2 * A[p][r]);
                const double t = (theta >= 0 ? 1 : -1) / (std::fabs(theta) + std::sqrt(theta * theta + 1));
                const double c = 1 / std::sqrt(t * t + 1), s = t * c;
                for (int k = 0; k < 4; ++k) {   // A = A J
                    const double akp = A[k][p], akr = A[k][r];
                    A[k][p] = c * akp - s * akr, A[k][r] = s * akp + c * akr;
                }
                for (int k = 0; k < 4; ++k) {   // A = J^T A
                    const double apk = A[p][k], ark = A[r][k];
                    A[p][k] = c * apk - s * ark, A[r][k] = s * apk + c * ark;
                }
                for (int k = 0; k < 4; ++k) {   // V = V J
                    const double vkp = V[k][p], vkr = V[k][r];
                    V[k][p] = c * vkp - s * vkr, V[k][r] = s * vkp + c * vkr;
                }
            }
    }
    int best = 0;
    for (int i = 1; i < 4; ++i)
        if (A[i][i] > A[best][best]) best = i;
    double len = 0;
    for (int k = 0; k < 4; ++k) len += V[k][best] * V[k][best];
    len = std::sqrt(len);
    for (int k = 0; k < 4; ++k) out[k] = len > 0 ? V[k][best] / len : (k == 0);
}

bool vec3(const Json::Value &v, V3 &out) {
    if (!v.isArray() || v.size() != 3) return false;
    for (int k = 0; k < 3; ++k) out[k] = v[k].asDouble();
    return true;
}

}  // namespace

Mat4 procrustes(const V3 *from, const V3 *to, int n) {
    Mat4 out;
    if (n <= 0) return out;
    V3 ca{}, cb{};
    for (int i = 0; i < n; ++i) ca = ca + from[i], cb = cb + to[i];
    ca = ca * (1.0 / n), cb = cb * (1.0 / n);
    double S[3][3] = {};
    for (int i = 0; i < n; ++i) {
        const V3 p = from[i] - ca, q = to[i] - cb;
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) S[r][c] += p[r] * q[c];
    }
    // Horn's quaternion method: the eigenvector of N with the largest eigenvalue, by Jacobi rotations
    // (power iteration from the identity stuck at a half turn, where it is an eigenvector too, and
    // crawled near one)
    const double xx = S[0][0], xy = S[0][1], xz = S[0][2], yx = S[1][0], yy = S[1][1], yz = S[1][2], zx = S[2][0],
                 zy = S[2][1], zz = S[2][2];
    double N[4][4] = {{xx + yy + zz, yz - zy, zx - xz, xy - yx},
                      {yz - zy, xx - yy - zz, xy + yx, zx + xz},
                      {zx - xz, xy + yx, -xx + yy - zz, yz + zy},
                      {xy - yx, zx + xz, yz + zy, -xx - yy + zz}};
    double q[4];
    largest_eigenvector(N, q);
    const double w = q[0], x = q[1], y = q[2], z = q[3];
    const double R[3][3] = {{1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y)},
                            {2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x)},
                            {2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y)}};
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) out.m[i][j] = R[i][j];
        out.m[i][3] = cb[i] - (R[i][0] * ca[0] + R[i][1] * ca[1] + R[i][2] * ca[2]);
    }
    return out;
}

bool Skeleton::load(const std::string &path, std::string &err) {
    std::ifstream f(path);
    Json::Value v;
    Json::CharReaderBuilder rb;
    std::string jerr;
    if (!f || !Json::parseFromStream(rb, f, &v, &jerr)) {
        err = path + ": " + (f ? jerr : "can't read it");
        return false;
    }
    // A wrong file's JSON (a value where an object is, a word where a number is) throws: not a hand model.
    bool good = true;
    try {
        const Json::Value &ax = v["joint_rotation_axes"], &rp = v["joint_rest_positions"],
                          &lr = v["landmark_rest_positions"], &bi = v["landmark_rest_bone_indices"],
                          &bw = v["landmark_rest_bone_weights"], &jl = v["joint_limits"], &wr = v["wrist_rigid_points"];
        if (ax.size() != kJoints || rp.size() != kJoints || lr.size() != kLandmarks || bi.size() != kLandmarks ||
            bw.size() != kLandmarks || jl.size() != kJoints || wr.size() != 7) {
            err = path + ": not a hand model (22 joints, 21 landmarks and 7 wrist points)";
            return false;
        }
        for (int j = 0; j < kJoints; ++j) {
            good = good && vec3(ax[j], axes[j]) && vec3(rp[j], rest[j]) && jl[j].size() == 2;
            if (good) limits[j] = {jl[j][0].asFloat(), jl[j][1].asFloat()};
        }
        for (int i = 0; i < kLandmarks && good; ++i) {
            good = vec3(lr[i], landmark_rest[i]);
            for (int k = 0; k < 3; ++k) {
                bone_index[i][k] = k < int(bi[i].size()) ? bi[i][k].asInt() : 0;
                bone_weight[i][k] = k < int(bw[i].size()) ? bw[i][k].asFloat() : 0.0f;
            }
        }
        for (int i = 0; i < 7 && good; ++i) good = vec3(wr[i], wrist_rigid[i]);
    } catch (const Json::Exception &e) {
        err = path + ": not a hand model (" + e.what() + ")";
        return false;
    }
    if (!good) err = path + ": a point isn't 3 numbers";
    return good;
}

Skeleton Skeleton::scaled(double s) const {
    Skeleton r = *this;
    for (V3 &p : r.rest) p = p * s;
    for (V3 &p : r.landmark_rest) p = p * s;
    return r;
}

Angles Skeleton::neutral() const {
    Angles a{};
    for (int j = 0; j < kJoints; ++j) a[j] = 0.5f * (limits[j][0] + limits[j][1]);
    return a;
}

Points Skeleton::skin(const Angles &angles, const Mat4 &wrist) const {
    // each joint turns about its rest position
    Mat4 local[20];
    for (int j = 0; j < 20; ++j) {
        double R[3][3];
        axis_angle(axes[j], angles[j], R);
        const V3 p = rest[j];
        for (int i = 0; i < 3; ++i) {
            for (int k = 0; k < 3; ++k) local[j].m[i][k] = R[i][k];
            local[j].m[i][3] = p[i] - (R[i][0] * p[0] + R[i][1] * p[1] + R[i][2] * p[2]);
        }
    }
    // 17 bone frames: root, wrist, then 3 a digit (after its 2nd, 3rd and 4th joints)
    Mat4 frames[17];
    frames[0] = frames[1] = wrist;
    for (int d = 0; d < 5; ++d) {
        const Mat4 m1 = wrist * local[4 * d], m2 = m1 * local[4 * d + 1], m3 = m2 * local[4 * d + 2],
                   m4 = m3 * local[4 * d + 3];
        frames[2 + 3 * d] = m2, frames[3 + 3 * d] = m3, frames[4 + 3 * d] = m4;
    }
    Points out{};
    for (int i = 0; i < kLandmarks; ++i) {
        float w[17] = {};   // one weight a bone; as theirs, a bone's last entry wins
        for (int k = 0; k < 3; ++k)
            if (bone_weight[i][k] != 0 && bone_index[i][k] >= 0 && bone_index[i][k] < 17) w[bone_index[i][k]] = bone_weight[i][k];
        V3 p{};
        for (int b = 0; b < 17; ++b)
            if (w[b] != 0) p = p + frames[b].apply(landmark_rest[i]) * w[b];
        out[i] = p;
    }
    return out;
}

Points to_mediapipe(const Points &u, V3 thumb_base) {
    return {u[5],  thumb_base, u[6],  u[7],  u[0],  u[8],  u[9],  u[10], u[1],  u[11], u[12],
            u[13], u[2],       u[14], u[15], u[16], u[3],  u[17], u[18], u[19], u[4]};
}

Mat4 wrist_from_mediapipe(const Skeleton &skel, const V3 *mp, bool right) {
    const Points open = skel.skin(Angles{}, Mat4{});
    // the wrist and the four finger bases: the palm, which doesn't bend
    const V3 src[5] = {open[5], open[8], open[11], open[14], open[17]};
    V3 dst[5] = {mp[0], mp[5], mp[9], mp[13], mp[17]};
    if (!right) return procrustes(src, dst, 5);
    for (V3 &p : dst) p[0] = -p[0];   // fit the left skeleton to the mirrored right hand, then mirror back
    return Mat4::scale(-1, 1, 1) * procrustes(src, dst, 5);
}

Mat4 head_from_camera(const Camera &cam) {
    Mat4 r;
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) r.m[i][j] = cam.R[i][j];
        r.m[i][3] = cam.origin[i];
    }
    return r;
}

int visible_points(const Camera &cam, const V3 *pts, int n) {
    int count = 0;
    for (int i = 0; i < n; ++i) {
        double depth;
        const V2 uv = cam.project(pts[i], &depth);
        count += depth > 0 && uv[0] >= 0 && uv[1] >= 0 && uv[0] <= cam.width - 1 && uv[1] <= cam.height - 1;
    }
    return count;
}

bool make_crop(const Camera &cam, const V3 *pts, int n, bool mirror, V3 up, double focal_mul, CropCamera &out) {
    if (n <= 0) return false;
    V3 lo = pts[0], hi = pts[0];
    for (int i = 1; i < n; ++i)
        for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], pts[i][k]), hi[k] = std::max(hi[k], pts[i][k]);
    const V3 centre = (lo + hi) * 0.5;
    const Mat4 e2w0 = head_from_camera(cam);
    V3 dir = e2w0.inverse().apply(centre);
    if (norm(dir) < 1e-9) return false;
    dir = unit(dir);
    // the smallest rotation taking +z to DIR (their from_two_vectors)
    const double v[3] = {-dir[1], dir[0], 0}, s2 = v[0] * v[0] + v[1] * v[1], c = dir[2];
    const double K[3][3] = {{0, -v[2], v[1]}, {v[2], 0, -v[0]}, {-v[1], v[0], 0}};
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
    // roll about the new z so UP points up (-y) in the crop
    const V3 u = e2w.inverse().rotate(up);
    const double th = std::atan2(u[0], -u[1]), ct = std::cos(th), st = std::sin(th);
    Mat4 m = e2w;
    for (int i = 0; i < 3; ++i) {
        const double a = e2w.m[i][0], b = e2w.m[i][1];
        m.m[i][0] = a * ct + b * st;
        m.m[i][1] = -a * st + b * ct;
    }
    Mat4 w2e = m.inverse();
    if (mirror) w2e = Mat4::scale(-1, 1, 1) * w2e;
    // the focal length that fits every point
    double ndc = 0;
    for (int i = 0; i < n; ++i) {
        const V3 p = w2e.apply(pts[i]);
        if (p[2] < 1e-4) return false;
        ndc = std::max({ndc, std::fabs(p[0] / p[2]), std::fabs(p[1] / p[2])});
    }
    out.c = (kCrop - 1) / 2.0;
    if (ndc <= 0) return false;
    const double f = out.c / ndc;
    if (f < 5) return false;
    out.f = f * focal_mul;
    out.world_to_eye = w2e;
    return true;
}

namespace {

// Where each crop pixel is in the camera image: exact (the fisheye model) on a grid every kGrid pixels, bilinear
// between, the model on 25 x 25 points instead of 96 x 96. On the Frame's lenses that's within 0.07 of a crop pixel
// of the exact point for a hand 25 cm away and 55 degrees off the camera's axis, closer for the rest
// (questgeom_test). Exact everywhere when a grid point is behind the camera.
constexpr int kGrid = 4, kNodes = kCrop / kGrid + 1;
static_assert(kCrop % kGrid == 0, "the grid's last points are on the crop's far edges");

// each crop pixel's bilinear sample of IMAGE, 0-255 (0 outside it), to PUT(index, value)
template <class Put>
void warp(const Camera &cam, const CropCamera &crop, const uint8_t *image, int width, int height, int stride, Put put) {
    const Mat4 cam_from_eye = head_from_camera(cam).inverse() * crop.world_to_eye.inverse();
    auto ray = [&](double x, double y) { return cam_from_eye.rotate({(x - crop.c) / crop.f, (y - crop.c) / crop.f, 1.0}); };
    float nx[kNodes][kNodes], ny[kNodes][kNodes];
    bool grid = true;
    for (int j = 0; j < kNodes && grid; ++j)
        for (int i = 0; i < kNodes && grid; ++i) {
            const V3 p = ray(i * kGrid, j * kGrid);
            grid = p[2] > 0;
            if (grid) {
                const V2 uv = cam.project_cam(p);
                nx[j][i] = float(uv[0]);
                ny[j][i] = float(uv[1]);
            }
        }
    const float wlim = float(width - 1), hlim = float(height - 1);
    auto sample_checked = [&](float u, float v) -> float {
        if (!(u >= 0.f && v >= 0.f && u < wlim && v < hlim)) return 0.0f;
        const int x0 = int(u), y0 = int(v);
        const float fx = u - float(x0), fy = v - float(y0);
        const uint8_t *r0 = image + size_t(y0) * stride + x0, *r1 = r0 + stride;
        return (r0[0] * (1.f - fx) + r0[1] * fx) * (1.f - fy) + (r1[0] * (1.f - fx) + r1[1] * fx) * fy;
    };
    if (!grid) {
        for (int y = 0; y < kCrop; ++y)
            for (int x = 0; x < kCrop; ++x) {
                const V3 p = ray(x, y);
                if (p[2] > 0) {
                    const V2 uv = cam.project_cam(p);
                    put(y * kCrop + x, sample_checked(float(uv[0]), float(uv[1])));
                } else {
                    put(y * kCrop + x, 0.0f);
                }
            }
        return;
    }
    // Cell-based float stepping over the 24x24 grid of 4x4 pixel blocks: no per-pixel
    // division/modulo, and interior cells whose four corners lie inside the image skip bounds checks.
    constexpr float kInv = 1.0f / kGrid;
    for (int j = 0; j < kNodes - 1; ++j) {
        const int ybase = j * kGrid;
        for (int i = 0; i < kNodes - 1; ++i) {
            const int xbase = i * kGrid;
            const float u00 = nx[j][i], u10 = nx[j][i + 1], u01 = nx[j + 1][i], u11 = nx[j + 1][i + 1];
            const float v00 = ny[j][i], v10 = ny[j][i + 1], v01 = ny[j + 1][i], v11 = ny[j + 1][i + 1];
            const float umin = std::min(std::min(u00, u10), std::min(u01, u11));
            const float umax = std::max(std::max(u00, u10), std::max(u01, u11));
            const float vmin = std::min(std::min(v00, v10), std::min(v01, v11));
            const float vmax = std::max(std::max(v00, v10), std::max(v01, v11));
            const bool inside = (umin >= 0.f && vmin >= 0.f && umax < wlim && vmax < hlim);
            const float duL = (u01 - u00) * kInv, dvL = (v01 - v00) * kInv;
            const float duR = (u11 - u10) * kInv, dvR = (v11 - v10) * kInv;
            float uL = u00, vL = v00, uR = u10, vR = v10;
            if (inside) {
                for (int dy = 0; dy < kGrid; ++dy) {
                    const int row_idx = (ybase + dy) * kCrop + xbase;
                    const float du = (uR - uL) * kInv, dv = (vR - vL) * kInv;
                    float u = uL, v = vL;
                    for (int dx = 0; dx < kGrid; ++dx) {
                        const int x0 = int(u), y0 = int(v);
                        const float fx = u - float(x0), fy = v - float(y0);
                        const uint8_t *r0 = image + size_t(y0) * stride + x0, *r1 = r0 + stride;
                        const float top = float(r0[0]) + (float(r0[1]) - float(r0[0])) * fx;
                        const float bot = float(r1[0]) + (float(r1[1]) - float(r1[0])) * fx;
                        put(row_idx + dx, top + (bot - top) * fy);
                        u += du;
                        v += dv;
                    }
                    uL += duL; vL += dvL; uR += duR; vR += dvR;
                }
            } else {
                for (int dy = 0; dy < kGrid; ++dy) {
                    const int row_idx = (ybase + dy) * kCrop + xbase;
                    const float du = (uR - uL) * kInv, dv = (vR - vL) * kInv;
                    float u = uL, v = vL;
                    for (int dx = 0; dx < kGrid; ++dx) {
                        put(row_idx + dx, sample_checked(u, v));
                        u += du;
                        v += dv;
                    }
                    uL += duL; vL += dvL; uR += duR; vR += dvR;
                }
            }
        }
    }
}

}  // namespace

void warp_crop(const Camera &cam, const CropCamera &crop, const uint8_t *image, int width, int height, int stride,
               float *out) {
    warp(cam, crop, image, width, height, stride, [out](int i, float v) { out[i] = v / 255.0f; });
}

void warp_crop(const Camera &cam, const CropCamera &crop, const uint8_t *image, int width, int height, int stride,
               uint8_t *out) {
    warp(cam, crop, image, width, height, stride, [out](int i, float v) { out[i] = uint8_t(std::min(v + 0.5f, 255.f)); });
}

}  // namespace quest
