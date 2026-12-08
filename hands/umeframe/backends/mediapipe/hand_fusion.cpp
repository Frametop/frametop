#include "backends/mediapipe/hand_fusion.h"

#include <algorithm>
#include <cmath>

namespace fht::mediapipe {

namespace {

// 3x3 symmetric solve via Cramer's rule. False if singular.
bool solve3(const double A[3][3], const double b[3], double x[3]) {
    double det = A[0][0] * (A[1][1] * A[2][2] - A[1][2] * A[2][1]) - A[0][1] * (A[1][0] * A[2][2] - A[1][2] * A[2][0]) +
                 A[0][2] * (A[1][0] * A[2][1] - A[1][1] * A[2][0]);
    if (std::fabs(det) < 1e-12) return false;
    for (int c = 0; c < 3; ++c) {
        double M[3][3];
        for (int r = 0; r < 3; ++r)
            for (int k = 0; k < 3; ++k) M[r][k] = k == c ? b[r] : A[r][k];
        x[c] = (M[0][0] * (M[1][1] * M[2][2] - M[1][2] * M[2][1]) - M[0][1] * (M[1][0] * M[2][2] - M[1][2] * M[2][0]) +
                M[0][2] * (M[1][0] * M[2][1] - M[1][1] * M[2][0])) / det;
    }
    return true;
}

// Accumulates (I - d d^T) and (I - d d^T) p for a ray through p with unit direction d.
void add_ray(double A[3][3], double b[3], Vec3 p, Vec3 d, double w = 1.0) {
    double dv[3] = {d.x, d.y, d.z}, pv[3] = {p.x, p.y, p.z};
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) {
            double m = ((r == c) ? 1.0 : 0.0) - dv[r] * dv[c];
            A[r][c] += w * m;
            b[r] += w * m * pv[c];
        }
}

}  // namespace

std::array<Vec3, kMpJoints> place_mono(const CameraHand& h) {
    // Joint i = t + shape_i must lie on ray i: minimize sum |(I - r r^T)(t + shape_i - origin)|^2 over t.
    double A[3][3] = {}, b[3] = {};
    for (int i = 0; i < kMpJoints; ++i) add_ray(A, b, h.origin - h.shape[i], h.rays[i]);
    double t[3];
    std::array<Vec3, kMpJoints> out{};
    if (!solve3(A, b, t)) return out;
    Vec3 tv{static_cast<float>(t[0]), static_cast<float>(t[1]), static_cast<float>(t[2])};
    for (int i = 0; i < kMpJoints; ++i) out[i] = tv + h.shape[i];
    return out;
}

bool triangulate(const std::vector<Vec3>& origins, const std::vector<Vec3>& dirs, Vec3& out) {
    if (origins.size() < 2) return false;
    // Rays must not be nearly parallel (> ~1 degree apart), else depth is unreliable.
    float best = 0;
    for (size_t i = 0; i < dirs.size(); ++i)
        for (size_t j = i + 1; j < dirs.size(); ++j) best = std::max(best, length(cross(dirs[i], dirs[j])));
    if (best < 0.017f) return false;
    double A[3][3] = {}, b[3] = {};
    for (size_t i = 0; i < origins.size(); ++i) add_ray(A, b, origins[i], dirs[i]);
    double x[3];
    if (!solve3(A, b, x)) return false;
    out = {static_cast<float>(x[0]), static_cast<float>(x[1]), static_cast<float>(x[2])};
    return true;
}

Pose fit_rigid(const std::array<Vec3, kMpJoints>& from, const std::array<Vec3, kMpJoints>& to,
               const std::array<float, kMpJoints>& weight) {
    double wsum = 0;
    Vec3 ca{}, cb{};
    for (int i = 0; i < kMpJoints; ++i) {
        wsum += weight[i];
        ca = ca + from[i] * weight[i];
        cb = cb + to[i] * weight[i];
    }
    Pose out;
    if (wsum <= 0) return out;
    ca = ca * static_cast<float>(1.0 / wsum);
    cb = cb * static_cast<float>(1.0 / wsum);
    double S[3][3] = {};
    for (int i = 0; i < kMpJoints; ++i) {
        Vec3 p = from[i] - ca, q = to[i] - cb;
        double pa[3] = {p.x, p.y, p.z}, qa[3] = {q.x, q.y, q.z};
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) S[r][c] += weight[i] * pa[r] * qa[c];
    }
    double xx = S[0][0], xy = S[0][1], xz = S[0][2], yx = S[1][0], yy = S[1][1], yz = S[1][2], zx = S[2][0],
           zy = S[2][1], zz = S[2][2];
    double N[4][4] = {{xx + yy + zz, yz - zy, zx - xz, xy - yx},
                      {yz - zy, xx - yy - zz, xy + yx, zx + xz},
                      {zx - xz, xy + yx, -xx + yy - zz, yz + zy},
                      {xy - yx, zx + xz, yz + zy, -xx - yy + zz}};
    // Largest eigenvector by power iteration (shifted so every eigenvalue is positive).
    double shift = 0;
    for (auto& row : N)
        for (double v : row) shift += std::fabs(v);
    for (int i = 0; i < 4; ++i) N[i][i] += shift;
    double q[4] = {1, 0, 0, 0};
    for (int it = 0; it < 100; ++it) {
        double n[4] = {};
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c) n[r] += N[r][c] * q[c];
        double len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2] + n[3] * n[3]);
        if (len < 1e-12) break;
        for (int r = 0; r < 4; ++r) q[r] = n[r] / len;
    }
    out.orientation = {static_cast<float>(q[0]), static_cast<float>(q[1]), static_cast<float>(q[2]),
                       static_cast<float>(q[3])};
    out.position = cb - rotate(out.orientation, ca);
    return out;
}

std::vector<Hand3D> fuse(const std::vector<CameraHand>& views, float max_gap, const FusePrevious* prev) {
    struct Group {
        std::vector<int> members;
        Vec3 wrist;
        float vote = 0;  // > 0 right, < 0 left
        float presence = 0;
    };
    std::vector<std::array<Vec3, kMpJoints>> mono(views.size());
    for (size_t i = 0; i < views.size(); ++i) mono[i] = place_mono(views[i]);
    std::vector<Group> groups;
    for (size_t i = 0; i < views.size(); ++i) {
        Group* g = nullptr;
        float best = max_gap;
        for (auto& c : groups) {
            float d = distance(c.wrist, mono[i][0]);
            bool same_cam = false;
            for (int m : c.members) same_cam |= views[m].camera == views[i].camera;
            if (d < best && !same_cam) best = d, g = &c;
        }
        if (!g) {
            groups.push_back({});
            g = &groups.back();
            g->wrist = mono[i][0];
        }
        g->members.push_back(static_cast<int>(i));
        float s = views[i].right_score;
        float v = s < 0 ? (views[i].right ? 0.5f : -0.5f) : (s - 0.5f);
        g->vote += v * views[i].presence;
        g->presence = std::max(g->presence, views[i].presence);
    }
    // Biggest, most confident groups first.
    std::sort(groups.begin(), groups.end(), [](const Group& x, const Group& y) {
        return x.members.size() != y.members.size() ? x.members.size() > y.members.size() : x.presence > y.presence;
    });
    if (groups.size() > 4) groups.resize(4);
    const Group* by_side[2] = {nullptr, nullptr};
    bool kept[2] = {false, false};  // side carried over from last frame
    // 1. A hand that was followed last frame keeps its side (nearest first).
    if (prev) {
        for (int pass = 0; pass < 2; ++pass) {
            float best = 0.15f;
            int bs = -1;
            const Group* bg = nullptr;
            for (int k = 0; k < 2; ++k) {
                if (!prev->valid[k] || by_side[k]) continue;
                for (auto& g : groups) {
                    if (&g == by_side[0] || &g == by_side[1]) continue;
                    float d = distance(g.wrist, prev->wrist[k]);
                    if (d < best) best = d, bs = k, bg = &g;
                }
            }
            if (!bg) break;
            by_side[bs] = bg;
            kept[bs] = true;
        }
    }
    // 2. New hands: the cameras' vote if clear, else which side of the head the wrist is on.
    for (auto& g : groups) {
        if (&g == by_side[0] || &g == by_side[1]) continue;
        int want = std::fabs(g.vote) > 0.15f ? (g.vote > 0 ? 1 : 0) : (g.wrist.x > 0 ? 1 : 0);
        if (!by_side[want]) {
            by_side[want] = &g;
            continue;
        }
        int other = 1 - want;  // side taken: probably the other hand, if it sits on that side
        bool fits = other == 1 ? g.wrist.x > by_side[want]->wrist.x : g.wrist.x < by_side[want]->wrist.x;
        if (!by_side[other] && fits) by_side[other] = &g;
    }
    // 3. Two brand-new hands the wrong way round (left one on the right): the model's left/right guess is
    //    unreliable on these cameras, crossed hands are rare. Swap.
    if (by_side[0] && by_side[1] && !kept[0] && !kept[1] && by_side[0]->wrist.x > by_side[1]->wrist.x + 0.05f)
        std::swap(by_side[0], by_side[1]);

    std::vector<Hand3D> out;
    for (int side = 0; side < 2; ++side) {
        const Group* best = by_side[side];
        if (!best) continue;
        Hand3D h;
        h.right = side == 1;
        h.presence = best->presence;
        h.cameras = static_cast<int>(best->members.size());
        int lead = best->members[0];
        for (int m : best->members)
            if (views[m].presence > views[lead].presence) lead = m;
        h.joints = mono[lead];
        if (best->members.size() >= 2) {
            // Triangulate what the views allow, then lay the lead view's metric hand shape onto those points.
            std::array<Vec3, kMpJoints> tri = h.joints;
            std::array<float, kMpJoints> w{};
            int good = 0;
            for (int j = 0; j < kMpJoints; ++j) {
                std::vector<Vec3> o, d;
                for (int m : best->members) {
                    o.push_back(views[m].origin);
                    d.push_back(views[m].rays[j]);
                }
                if (triangulate(o, d, tri[j])) {
                    // Palm points are steadier than fingertips: trust them more.
                    w[j] = (j == 0 || j == 1 || j == 5 || j == 9 || j == 13 || j == 17) ? 2.0f : 1.0f;
                    ++good;
                }
            }
            if (good >= 6) {
                Pose fit = fit_rigid(views[lead].shape, tri, w);
                for (int j = 0; j < kMpJoints; ++j) h.joints[j] = transform(fit, views[lead].shape[j]);
            }
        }
        out.push_back(h);
    }
    return out;
}

HandState to_openxr(const Hand3D& h, int64_t ts) {
    HandState s;
    s.side = h.right ? Side::Right : Side::Left;
    s.tracked = true;
    s.confidence = h.presence;
    s.timestamp_ns = ts;
    const auto& P = h.joints;
    auto set = [&](Joint j, Vec3 p) { s.joints[static_cast<int>(j)].pose.position = p; };
    Vec3 wrist = P[0];
    set(Joint::Wrist, wrist);
    set(Joint::Palm, lerp(wrist, P[9], 0.5f));
    set(Joint::ThumbMetacarpal, P[1]);
    set(Joint::ThumbProximal, P[2]);
    set(Joint::ThumbDistal, P[3]);
    set(Joint::ThumbTip, P[4]);
    const Joint first[4] = {Joint::IndexMetacarpal, Joint::MiddleMetacarpal, Joint::RingMetacarpal, Joint::LittleMetacarpal};
    for (int f = 0; f < 4; ++f) {
        int base = static_cast<int>(first[f]), mcp = 5 + 4 * f;
        set(first[f], lerp(wrist, P[mcp], 0.15f));  // metacarpal base, just in front of the wrist
        for (int k = 0; k < 4; ++k) s.joints[base + 1 + k].pose.position = P[mcp + k];
    }
    // Back-of-hand direction: forward x across, signed by side (see synthetic_hand: right thumb on -X when palm down).
    Vec3 forward = normalize(P[9] - wrist, {0, 0, -1});
    Vec3 across = P[5] - P[17];  // index base - pinky base
    Vec3 dorsal = normalize(h.right ? cross(forward, across) : cross(across, forward), {0, 1, 0});
    auto orient_chain = [&](Joint firstj, int count, bool bend_up) {
        int base = static_cast<int>(firstj);
        for (int k = 0; k < count; ++k) {
            int a = base + (k < count - 1 ? k : k - 1);
            Vec3 dir = s.joints[a + 1].pose.position - s.joints[a].pose.position;
            // Fingers: "up" from the bone and the hand's across axis (the axis fingers curl about), not the back of
            // the hand. A curled bone points almost along the back-of-hand axis, where that choice flipped the frame
            // half a turn (finger plates spinning as the hand closes).
            Vec3 up = dorsal;
            if (bend_up) {
                Vec3 c = h.right ? cross(dir, across) : cross(across, dir);
                if (length(c) > 1e-6f) up = c;
            }
            s.joints[base + k].pose.orientation = look_rotation(dir, up);
        }
    };
    orient_chain(Joint::ThumbMetacarpal, 4, false);
    for (Joint f : first) orient_chain(f, 5, true);
    s.joints[static_cast<int>(Joint::Wrist)].pose.orientation = look_rotation(forward, dorsal);
    s.joints[static_cast<int>(Joint::Palm)].pose.orientation = look_rotation(forward, dorsal);
    for (int j = 0; j < kJointCount; ++j) s.joints[j].radius = 0.009f;
    for (Joint t : {Joint::ThumbTip, Joint::IndexTip, Joint::MiddleTip, Joint::RingTip, Joint::LittleTip})
        s.joints[static_cast<int>(t)].radius = 0.007f;
    return s;
}

std::array<Vec3, kMpJoints> from_openxr(const HandState& h) {
    std::array<Vec3, kMpJoints> P{};
    P[0] = h.pos(Joint::Wrist);
    P[1] = h.pos(Joint::ThumbMetacarpal);
    P[2] = h.pos(Joint::ThumbProximal);
    P[3] = h.pos(Joint::ThumbDistal);
    P[4] = h.pos(Joint::ThumbTip);
    const Joint first[4] = {Joint::IndexMetacarpal, Joint::MiddleMetacarpal, Joint::RingMetacarpal, Joint::LittleMetacarpal};
    for (int f = 0; f < 4; ++f)
        for (int k = 0; k < 4; ++k) P[5 + 4 * f + k] = h.joints[static_cast<int>(first[f]) + 1 + k].pose.position;
    return P;
}

}  // namespace fht::mediapipe
