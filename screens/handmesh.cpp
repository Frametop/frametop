// Rendered hands, the CPU side (see handmesh.h).
#include "handmesh.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace handmesh {
namespace {

struct V {
    double x, y, z;
    V(double a = 0, double b = 0, double c = 0) : x(a), y(b), z(c) {}
    explicit V(const float p[3]) : x(p[0]), y(p[1]), z(p[2]) {}
    V operator+(const V &o) const { return {x + o.x, y + o.y, z + o.z}; }
    V operator-(const V &o) const { return {x - o.x, y - o.y, z - o.z}; }
    V operator*(double k) const { return {x * k, y * k, z * k}; }
    double dot(const V &o) const { return x * o.x + y * o.y + z * o.z; }
    V cross(const V &o) const { return {y * o.z - z * o.y, z * o.x - x * o.z, x * o.y - y * o.x}; }
    double norm() const { return std::sqrt(dot(*this)); }
    V unit() const {
        const double n = norm();
        return n > 1e-12 ? *this * (1 / n) : V{};
    }
};

// Any unit vector square to d.
V Square(const V &d) {
    const V a = std::fabs(d.x) < 0.9 ? V(1, 0, 0) : V(0, 1, 0);
    return d.cross(a).unit();
}

void Push(Mesh &m, const V &p, const V &n) {
    m.v.push_back({{float(p.x), float(p.y), float(p.z)}, {float(n.x), float(n.y), float(n.z)}, 0});
}

constexpr int kAround = 10;   // a capsule's segments around its axis
constexpr int kCap = 3;       // ...and along each round end

}  // namespace

void AddCapsule(const handcut::Capsule &c, Mesh &out) {
    const V a(c.a), b(c.b);
    V d = b - a;
    if (d.norm() < 1e-6) d = V(0, 1, 0);
    d = d.unit();
    const V u = Square(d), w = d.cross(u);
    const size_t base = out.v.size();
    if (base + (2 * kCap + 2) * kAround > 65535) return;
    static double around[kAround][2], along[2 * kCap + 2][2];   // cos, sin
    static const bool once = [] {
        for (int i = 0; i < kAround; ++i) around[i][0] = std::cos(i * 2 * M_PI / kAround), around[i][1] = std::sin(i * 2 * M_PI / kAround);
        for (int r = 0; r < 2 * kCap + 2; ++r) {
            const double th = (r <= kCap ? r - kCap : r - kCap - 1) * (M_PI / 2) / kCap;
            along[r][0] = std::cos(th), along[r][1] = std::sin(th);
        }
        return true;
    }();
    (void)once;
    // rings from a's pole to b's: a's round end (-90..0 degrees), then b's (0..90)
    const int rings = 2 * kCap + 2;
    for (int k = 0; k < rings; ++k) {
        const bool end = k > kCap;
        const V centre = end ? b : a;
        const double r = end ? c.rb : c.ra;
        for (int i = 0; i < kAround; ++i) {
            const V n = d * along[k][1] + (u * around[i][0] + w * around[i][1]) * along[k][0];
            Push(out, centre + n * r, n);
        }
    }
    for (int r = 0; r + 1 < rings; ++r)
        for (int i = 0; i < kAround; ++i) {
            const int j = (i + 1) % kAround;
            const uint16_t p0 = uint16_t(base + r * kAround + i), p1 = uint16_t(base + r * kAround + j);
            const uint16_t q0 = uint16_t(p0 + kAround), q1 = uint16_t(p1 + kAround);
            out.idx.insert(out.idx.end(), {p0, p1, q1, p0, q1, q0});
        }
}

void AddHull(const std::vector<std::array<float, 3>> &pts, Mesh &out) {
    const size_t n = pts.size();
    if (n < 4) return;
    V mid;
    for (const auto &p : pts) mid = mid + V(p.data()) * (1.0 / n);
    // every triangle with all the points on one side of it is on the hull (n is at most 16:
    // a few thousand dot products); a face of more than 3 points comes out as overlapping
    // triangles in its plane, which draw the same
    for (size_t i = 0; i < n; ++i)
        for (size_t j = i + 1; j < n; ++j)
            for (size_t k = j + 1; k < n; ++k) {
                const V a(pts[i].data()), b(pts[j].data()), c(pts[k].data());
                V nrm = (b - a).cross(c - a);
                const double len = nrm.norm();
                if (len < 1e-9) continue;
                nrm = nrm * (1 / len);
                bool above = false, below = false;
                for (size_t q = 0; q < n && !(above && below); ++q) {
                    const double s = (V(pts[q].data()) - a).dot(nrm);
                    above |= s > 1e-5, below |= s < -1e-5;
                }
                if (above && below) continue;
                const bool flip = (mid - a).dot(nrm) > 0;   // outward, and wound counterclockwise seen from there
                if (flip) nrm = nrm * -1;
                if (out.v.size() + 3 > 65535) return;
                const uint16_t at = uint16_t(out.v.size());
                Push(out, a, nrm), Push(out, flip ? c : b, nrm), Push(out, flip ? b : c, nrm);
                out.idx.insert(out.idx.end(), {at, uint16_t(at + 1), uint16_t(at + 2)});
            }
}

void RoundHulls(Mesh &m) {
    const size_t n = m.v.size();
    std::vector<V> mean(n);
    for (size_t i = m.hulls; i < n; ++i) {
        // the faces' normals at this corner, each once (a face of more than 3 points is several triangles)
        V seen[16];
        int faces = 0;
        for (size_t j = m.hulls; j < n; ++j) {
            if (std::memcmp(m.v[i].p, m.v[j].p, sizeof m.v[i].p)) continue;
            const V nj(m.v[j].n);
            bool had = false;
            for (int k = 0; k < faces && !had; ++k) had = seen[k].dot(nj) > 0.999;
            if (!had && faces < 16) seen[faces++] = nj, mean[i] = mean[i] + nj;
        }
    }
    for (size_t i = m.hulls; i < n; ++i) {
        const double len = mean[i].norm();
        if (len < 1e-6) continue;   // faces back to back (a piece with no thickness): as it was
        const V u = mean[i] * (1 / len);
        m.v[i].n[0] = float(u.x), m.v[i].n[1] = float(u.y), m.v[i].n[2] = float(u.z);
    }
}

void Build(const handcut::Hand &h, const double headPos[3], Mesh &out, float stub, const std::array<float, 5> *width,
           const handcut::Hull *arm) {
    out.clear();
    handcut::MatteParams p;
    p.shape = handcut::MatteShape::Mesh;
    p.marginDeg = p.motionMaxDeg = p.minMarginM = 0;
    p.forearm = stub > 0;
    if (width) p.width = *width;
    handcut::Matte matte;
    handcut::BuildMatte({h}, {}, headPos, p, matte);
    // the palm's pieces fill the gaps between the fingers' first bones and the knuckles: a
    // capsule from the wrist to each knuckle, under the palm's slab
    const float *w = h.p[0];
    for (int j : {5, 9, 13, 17}) {
        handcut::Capsule c{{w[0], w[1], w[2]}, {h.p[j][0], h.p[j][1], h.p[j][2]}, 0.012f, 0.0095f};
        AddCapsule(c, out);
    }
    for (const handcut::Capsule &c : matte.caps) AddCapsule(c, out);
    out.hulls = out.v.size();
    for (size_t i = 0; i < matte.hulls.size(); ++i) {
        const size_t first = out.v.size();
        AddHull(i == 2 && arm && !arm->v.empty() ? arm->v : matte.hulls[i].v, out);
        if (width && p.forearm && i == 2) {
            // Only fade the arm. A flexed wrist can put fingertips farther
            // along the forearm axis than the far ring.
            const V w(h.p[0]), axis = (V(h.elbow) - w).unit();
            for (size_t j = first; j < out.v.size(); ++j)
                out.v[j].back = float((V(out.v[j].p) - w).dot(axis));
            return;
        }
    }
    // how far behind the wrist each point is, along the hand; the forearm's stub ends just past
    // where it has faded out (the matte's goes on to 18 cm), so its square isn't bigger than that.
    // With no stub the palm's own pieces go a centimetre or so behind the wrist: left as they are
    const V wrist(h.p[0]), fwd = (V(h.p[9]) - wrist).unit();
    const double f[3] = {fwd.x, fwd.y, fwd.z};
    for (Vertex &v : out.v) {
        v.back = float(-(V(v.p) - wrist).dot(fwd));
        if (stub <= 0 || v.back <= stub) continue;
        for (int i = 0; i < 3; ++i) v.p[i] += float(f[i] * (v.back - stub));
        v.back = stub;
    }
}

bool Place(const Mesh &m, const double eyes[2][3], double margin, Quad &out, double grow, const Reprojection *view) {
    if (m.v.empty()) return false;
    const V e0(eyes[0][0], eyes[0][1], eyes[0][2]), e1(eyes[1][0], eyes[1][1], eyes[1][2]);
    const V head = (e0 + e1) * 0.5;
    V lo(1e9, 1e9, 1e9), hi(-1e9, -1e9, -1e9);
    for (const Vertex &v : m.v) {
        const V p = V(v.p) + V(v.n) * grow;
        lo = V(std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z));
        hi = V(std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z));
    }
    auto apparent = [&](const V &p, int eye) {
        if (!view) return p;
        const auto &a = view->map[eye].m;
        return V(V(a[0]).dot(p) + a[0][3], V(a[1]).dot(p) + a[1][3], V(a[2]).dot(p) + a[2][3]);
    };
    const V mid = (lo + hi) * 0.5;
    const V c = (apparent(mid, 0) + apparent(mid, 1)) * 0.5;
    const double dist = (head - c).norm();
    if (dist < 0.08) return false;
    const V z = (head - c) * (1 / dist);
    V y = V(0, 1, 0) - z * z.y;
    if (y.norm() < 1e-3) y = Square(z);
    y = y.unit();
    const V x = y.cross(z);
    // what each eye sees of the mesh, on the square's plane
    double half = 0;
    for (int eye = 0; eye < 2; ++eye) {
        const V &e = eye ? e1 : e0;
        const double ez = (e - c).dot(z);
        if (ez < 0.08) return false;
        for (const Vertex &v : m.v) {
            const V d = apparent(V(v.p) + V(v.n) * grow, eye) - e;
            const double dz = d.dot(z);        // negative: away from the eye, toward the square
            if (dz > -0.04) continue;          // at or behind the eye: clipped when drawn
            const V q = e + d * (-ez / dz) - c;
            half = std::max({half, std::fabs(q.dot(x)), std::fabs(q.dot(y))});
        }
    }
    if (half <= 0) return false;
    half = std::min(half * (1 + 2 * margin), 0.6);
    handcut::Mat &P = out.pose;
    const V cols[3] = {x, y, z};
    for (int col = 0; col < 3; ++col) {
        P.m[0][col] = float(cols[col].x), P.m[1][col] = float(cols[col].y), P.m[2][col] = float(cols[col].z);
    }
    P.m[0][3] = float(c.x), P.m[1][3] = float(c.y), P.m[2][3] = float(c.z);
    out.size = 2 * half;
    out.distance = dist;
    out.nearer = 1;
    return true;
}

void EyeMatrix(const Quad &q, const double eye[3], double nearM, double farM, float out[16], const handcut::Mat *map) {
    const handcut::Mat &P = q.pose;
    // room -> the square's frame: R^T (p - t)
    double R[3][4];
    for (int r = 0; r < 3; ++r) {
        double t = 0;
        for (int i = 0; i < 3; ++i) R[r][i] = P.m[i][r], t += P.m[i][r] * P.m[i][3];
        R[r][3] = -t;
    }
    double E[3];   // the eye in the square's frame
    for (int r = 0; r < 3; ++r) E[r] = R[r][0] * eye[0] + R[r][1] * eye[1] + R[r][2] * eye[2] + R[r][3];
    // the view from the eye, V = local - E; what it meets on the square, as clip coordinates:
    //   x = (ez Vx - ex Vz) / h,  y = -(ez Vy - ey Vz) / h (the top first),  w = -Vz
    //   z = A w + B (depth from nearM to farM along the view)
    const double h = q.size / 2, ex = E[0], ey = E[1], ez = E[2];
    const double A = (farM + nearM) / (farM - nearM), B = -2 * farM * nearM / (farM - nearM);
    const double K[4][4] = {{ez / h, 0, -ex / h, 0}, {0, -ez / h, ey / h, 0}, {0, 0, -A, B}, {0, 0, -1, 0}};
    // K * (local - E): fold -E into the translation, then K * [R | t - E]
    double L[4][4] = {};
    for (int r = 0; r < 3; ++r) {
        for (int i = 0; i < 3; ++i) L[r][i] = R[r][i];
        L[r][3] = R[r][3] - E[r];
    }
    if (map) {
        // Compose the same mapping used to bound the surface in Place.
        for (int r = 0; r < 3; ++r)
            for (int col = 0; col < 4; ++col) {
                double s = col == 3 ? L[r][3] : 0;
                for (int k = 0; k < 3; ++k) s += R[r][k] * map->m[k][col];
                L[r][col] = s;
            }
    }
    L[3][3] = 1;
    for (int r = 0; r < 4; ++r)
        for (int col = 0; col < 4; ++col) {
            double s = 0;
            for (int k = 0; k < 4; ++k) s += K[r][k] * L[k][col];
            out[col * 4 + r] = float(s);
        }
}

}  // namespace handmesh
