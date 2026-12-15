// Offline tests for ft-handview's CPU side: Room View's detector (roomview.h) against a fake
// shared state, the rendered hand's mesh and square (handmesh.cpp), the hand model's posing
// (handskin.cpp) for the bundled models and a person's own (handmodels.cpp), the robot hand's
// (handrobot.cpp), the drawn hand between and past the tracking's frames (handhold.h, handflow.h), and when it
// reaches the eyes (handtiming.h), the looks' fingertip glow (handstyle.h), and the glove looks'
// hand frame and fist (handgloves.h). No
// OpenVR, GPU or headset.
//
// Build and run: the justfile's test-c.
#include "../handcameraarm.h"
#include "../handcamerafeed.h"
#include "../handfitsample.h"
#include "../handgloves.h"
#include "../handmesh.h"
#include "../handroom.h"
#include "../../avatar/modelfile.h"
#include "../handmodels.h"
#include "../handflow.h"
#include "../handhold.h"
#include "../handrobot.h"
#include "../handskin.h"
#include "../handstyle.h"
#include "../handglide.h"
#include "../handtiming.h"
#include "../roomview.h"

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

int g_fail = 0, g_checks = 0;
void Check(bool ok, int line, const char *what) {
    ++g_checks;
    if (!ok) ++g_fail, std::printf("handview_test.cpp:%d: FAILED: %s\n", line, what);
}
#define CHECK(cond) Check((cond), __LINE__, #cond)
#define NEAR(a, b, tol) CHECK(std::fabs(double(a) - double(b)) <= (tol))

// A fake /dev/shm: the passthrough state with `enabled`, and a decoy of another size.
std::string FakeShm(int enabled) {
    static std::string dir;
    if (dir.empty()) {
        char tmpl[] = "/tmp/handview-test-XXXXXX";
        dir = mkdtemp(tmpl);
    }
    const std::string prefix = dir + "/u" + std::to_string(getuid()) + "-Shm_";
    std::string data(roomview::kStateSize, '\0');
    data[0] = 1, data[2] = char(enabled), data[3] = 1, data[4] = 1, data[6] = 1;
    FILE *f = std::fopen((prefix + "abc").c_str(), "wb");
    std::fwrite(data.data(), 1, data.size(), f);
    std::fclose(f);
    f = std::fopen((prefix + "decoy").c_str(), "wb");
    std::fwrite(data.data(), 1, 100, f);
    std::fclose(f);
    return dir;
}

void TestRoomView() {
    const int64_t s = 1'000'000'000;
    roomview::Detector d;
    d.SetDir(FakeShm(1));
    // no game: the construct's setting
    CHECK(d.Update(1 * s, false, true));
    CHECK(d.sharedEnabled() == 1);
    CHECK(!d.Update(2 * s, false, false));
    // a game: off until it's shown, then the events
    CHECK(!d.Update(3 * s, true, true));
    CHECK(!std::strcmp(d.why(), "VR game"));
    d.Event(roomview::kEventShown);
    CHECK(d.Update(4 * s, true, true));
    d.Event(roomview::kEventHidden);
    CHECK(!d.Update(5 * s, true, true));
    d.Event(12345);   // not ours
    CHECK(!d.Update(6 * s, true, true));
    // the game ends: its events are old
    d.Event(roomview::kEventHidden);
    CHECK(d.Update(7 * s, false, true));
    // passthrough disabled: off whatever else; enabled again: start over
    FakeShm(0);
    CHECK(!d.Update(8 * s, false, true));
    CHECK(d.sharedEnabled() == 0);
    CHECK(!std::strcmp(d.why(), "passthrough disabled"));
    FakeShm(1);
    CHECK(!d.Update(8 * s + 100, false, true));   // read at most twice a second
    CHECK(d.Update(9 * s, false, true));
    // forced
    d.SetForce(roomview::Force::Off);
    CHECK(!d.Update(10 * s, false, true));
    d.SetForce(roomview::Force::On);
    CHECK(d.Update(11 * s, true, false));
    roomview::Force f;
    CHECK(roomview::ParseForce("off", &f) && f == roomview::Force::Off);
    CHECK(!roomview::ParseForce("maybe", &f));
    // no state at all: the rest decides
    roomview::Detector none;
    none.SetDir("/nonexistent");
    CHECK(none.Update(1 * s, false, true));
    CHECK(none.sharedEnabled() == -1);
}

// An open hand, fingers up, palm toward a head at the origin, `z` metres ahead (OpenVR: -z).
handcut::Hand OpenHand(double x, double y, double z) {
    handcut::Hand h;
    for (int j = 0; j < 21; ++j) {
        const int finger = j == 0 ? 0 : (j - 1) / 4, k = j == 0 ? 0 : (j - 1) % 4 + 1;
        h.p[j][0] = float(x + (finger - 2) * 0.02);
        h.p[j][1] = float(y + (j == 0 ? 0 : 0.06 + 0.03 * k));
        h.p[j][2] = float(-z);
        h.radius[j] = 0.008f;
    }
    for (int b = 0; b < 20; ++b) h.bone[b] = 0.03f;
    h.elbow[0] = float(x), h.elbow[1] = float(y - 0.25), h.elbow[2] = float(-z + 0.05);
    h.hasElbow = true;
    h.v[0] = h.v[1] = h.v[2] = 0;
    return h;
}

void Apply(const float m[16], const float p[3], double out[4]) {
    for (int r = 0; r < 4; ++r) out[r] = m[r] * p[0] + m[4 + r] * p[1] + m[8 + r] * p[2] + m[12 + r];   // column-major
}

void TestRoomProjection() {
    handcamera::Params params;
    CHECK(params.matchRoom && handcamera::Command("match off", params) && !params.matchRoom);
    CHECK(handcamera::Command("match on", params) && params.matchRoom);
    // Look along -X from a translated head. Each lens is below and ahead
    // of its eye, with a baseline different from the user's IPD.
    const handcut::Mat head = {{{0, 0, 1, 1}, {0, 1, 0, 1.5}, {-1, 0, 0, -2}}};
    const double eyes[2][3] = {{1, 1.5, -1.97}, {1, 1.5, -2.03}};
    std::vector<handcamera::Cam> cams(2);
    handmesh::Reprojection view;
    CHECK(!handcamera::RoomProjection(cams, head, eyes, view));
    for (int e = 0; e < 2; ++e) {
        cams[e].name = e ? "passthrough_right" : "passthrough_left";
        cams[e].colour = true;
        cams[e].ring = e;
        cams[e].cal.origin = V3{e ? .032 : -.032, -.005, -.057};
    }
    CHECK(handcamera::RoomProjection(cams, head, eyes, view));
    handmesh::Mesh m;
    handmesh::AddCapsule({{.69f, 1.4f, -2.15f}, {.45f, 1.3f, -2.2f}, .012f, .008f}, m);
    handmesh::Quad q;
    CHECK(handmesh::Place(m, eyes, .04, q, 0, &view));
    for (int e = 0; e < 2; ++e) {
        // Compare the actual MVP against explicit ray intersections on
        // the room plane. A panel's MVP has no hand correction.
        float hand[16], panel[16];
        handmesh::EyeMatrix(q, eyes[e], .05, 3, hand, &view.map[e]);
        handmesh::EyeMatrix(q, eyes[e], .05, 3, panel);
        const double camera[3] = {.943, 1.495, e ? -2.032 : -1.968};
        bool inside = true, aligned = true;
        for (const auto &v : m.v) {
            float hit[3];
            double a[4], b[4];
            const double t = (-1 - camera[0]) / (v.p[0] - camera[0]);
            for (int j = 0; j < 3; ++j) hit[j] = float(camera[j] + t * (v.p[j] - camera[j]));
            Apply(hand, v.p, a);
            Apply(panel, hit, b);
            for (int j = 0; j < 2; ++j) {
                inside &= a[3] > 0 && std::abs(a[j] / a[3]) < 1;
                aligned &= std::abs(a[j] / a[3] - b[j] / b[3]) < 1e-5;
            }
        }
        CHECK(inside && aligned);
    }
    cams[0].ring = -1;
    CHECK(!handcamera::RoomProjection(cams, head, eyes, view));
}

void TestMesh() {
    // a hull: a unit cube's 8 corners make 12 faces' worth of triangles, all outward
    handmesh::Mesh m;
    std::vector<std::array<float, 3>> cube;
    for (int i = 0; i < 8; ++i) cube.push_back({float(i & 1), float(i >> 1 & 1), float(i >> 2 & 1)});
    handmesh::AddHull(cube, m);
    CHECK(m.idx.size() >= 36 && m.idx.size() % 3 == 0);
    bool outward = true;
    for (const handmesh::Vertex &v : m.v) {
        const double d = (v.p[0] - 0.5) * v.n[0] + (v.p[1] - 0.5) * v.n[1] + (v.p[2] - 0.5) * v.n[2];
        outward &= d > 0.4;
    }
    CHECK(outward);
    // every triangle wound counterclockwise seen from outside (the camera hands tell a piece's far side by it)
    const auto Wound = [](const handmesh::Mesh &mesh, const double mid[3]) {
        bool ok = !mesh.idx.empty();
        for (size_t t = 0; t + 2 < mesh.idx.size(); t += 3) {
            const float *a = mesh.v[mesh.idx[t]].p, *b = mesh.v[mesh.idx[t + 1]].p, *c = mesh.v[mesh.idx[t + 2]].p;
            const double u[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, w[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
            const double n[3] = {u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0]};
            const double out = n[0] * (a[0] - mid[0]) + n[1] * (a[1] - mid[1]) + n[2] * (a[2] - mid[2]);
            if (std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]) > 1e-9) ok &= out > 0;   // (a pole's triangles have no area)
        }
        return ok;
    };
    const double cubeMid[3] = {0.5, 0.5, 0.5}, capMid[3] = {0, 0.05, 0};
    CHECK(Wound(m, cubeMid));
    // its corners rounded: one normal a corner, along the cube's diagonal, so the faces stay joined
    // when they're drawn fatter
    handmesh::RoundHulls(m);
    bool diagonal = true;
    for (const handmesh::Vertex &v : m.v)
        for (int i = 0; i < 3; ++i) diagonal &= std::fabs(v.n[i] - (v.p[i] > 0.5f ? 1 : -1) / std::sqrt(3.0)) < 1e-5;
    CHECK(diagonal);
    // a capsule: every vertex at its radius from the axis' ends or side
    m.clear();
    handmesh::AddCapsule({{0, 0, 0}, {0, 0.1f, 0}, 0.01f, 0.01f}, m);
    CHECK(Wound(m, capMid));
    bool round = !m.v.empty();
    for (const handmesh::Vertex &v : m.v) {
        const double y = std::clamp(double(v.p[1]), 0.0, 0.1);
        const double r = std::sqrt(v.p[0] * v.p[0] + (v.p[1] - y) * (v.p[1] - y) + v.p[2] * v.p[2]);
        round &= std::fabs(r - 0.01) < 1e-5;
    }
    CHECK(round);
    for (uint16_t i : m.idx) CHECK(i < m.v.size());

    // the hand: a mesh, the forearm behind the wrist
    const handcut::Hand h = OpenHand(0.1, -0.2, 0.45);
    const double head[3] = {0, 0, 0};
    handmesh::Build(h, head, m);
    CHECK(m.v.size() > 500);
    float maxBack = -1, minBack = 1;
    for (const handmesh::Vertex &v : m.v) maxBack = std::max(maxBack, v.back), minBack = std::min(minBack, v.back);
    NEAR(maxBack, 0.11, 1e-4);  // the forearm's stub, to where it has faded out
    CHECK(minBack < -0.15);     // the fingertips
    CHECK(m.hulls > 0 && m.hulls < m.v.size());   // the capsules first, then the palm's convex pieces
    // ...ending sooner, or none of it: the palm's pieces end the hand at the wrist (the camera hands)
    handmesh::Mesh cut;
    handmesh::Build(h, head, cut, 0.03f);
    maxBack = -1;
    for (const handmesh::Vertex &v : cut.v) maxBack = std::max(maxBack, v.back);
    NEAR(maxBack, 0.03, 1e-4);
    handmesh::Build(h, head, cut, 0);
    CHECK(cut.v.size() > 500 && cut.v.size() < m.v.size());
    maxBack = -1;
    for (const handmesh::Vertex &v : cut.v) maxBack = std::max(maxBack, v.back);
    CHECK(maxBack > 0.005 && maxBack < 0.02);   // the wrist's ball and the slab's end

    // its square: at the hand, facing the head, holding what each eye sees of it
    const double eyes[2][3] = {{-0.032, 0, 0}, {0.032, 0, 0}};
    handmesh::Quad q;
    CHECK(handmesh::Place(m, eyes, 0.04, q));
    NEAR(q.distance, std::sqrt(0.1 * 0.1 + 0.2 * 0.2 + 0.45 * 0.45), 0.08);
    CHECK(q.size > 0.15 && q.size < 0.45);
    // drawn fatter, the square holds that too: 2 cm more each side (and its margin)
    handmesh::Quad fat;
    CHECK(handmesh::Place(m, eyes, 0.04, fat, 0.02));
    CHECK(fat.size > q.size + 0.035 && fat.size < q.size + 0.06);
    const double toHead[3] = {-q.pose.m[0][3], -q.pose.m[1][3], -q.pose.m[2][3]};
    const double n = std::sqrt(toHead[0] * toHead[0] + toHead[1] * toHead[1] + toHead[2] * toHead[2]);
    NEAR((q.pose.m[0][2] * toHead[0] + q.pose.m[1][2] * toHead[1] + q.pose.m[2][2] * toHead[2]) / n, 1, 1e-3);   // +z to the head
    CHECK(std::fabs(q.pose.m[0][1]) < 1e-6 || q.pose.m[1][1] > 0.8f);   // +y up (level square)
    for (int e = 0; e < 2; ++e) {
        float mvp[16];
        handmesh::EyeMatrix(q, eyes[e], 0.05, q.distance + 1, mvp);
        // every vertex inside the viewport, in front of the near plane
        bool inside = true;
        for (const handmesh::Vertex &v : m.v) {
            double c[4];
            Apply(mvp, v.p, c);
            inside &= c[3] > 0.05 && std::fabs(c[0] / c[3]) <= 1 && std::fabs(c[1] / c[3]) <= 1 && std::fabs(c[2] / c[3]) <= 1;
        }
        CHECK(inside);
        // a point on the square lands where it is on it: its top at the buffer's top (y -1)
        const double lx = 0.3 * q.size / 2, ly = 0.6 * q.size / 2;
        float p[3];
        for (int i = 0; i < 3; ++i) p[i] = float(q.pose.m[i][3] + q.pose.m[i][0] * lx + q.pose.m[i][1] * ly);
        double c[4];
        Apply(mvp, p, c);
        NEAR(c[0] / c[3], 0.3, 1e-3);
        NEAR(c[1] / c[3], -0.6, 1e-3);
    }
    // the eyes see a near point at different places: depth (the right eye sees it further left)
    float mvpL[16], mvpR[16];
    handmesh::EyeMatrix(q, eyes[0], 0.05, 2, mvpL), handmesh::EyeMatrix(q, eyes[1], 0.05, 2, mvpR);
    float nearPt[3];
    for (int i = 0; i < 3; ++i) nearPt[i] = float(q.pose.m[i][3] + q.pose.m[i][2] * 0.1);
    double cl[4], cr[4];
    Apply(mvpL, nearPt, cl), Apply(mvpR, nearPt, cr);
    CHECK(cr[0] / cr[3] < cl[0] / cl[3] - 0.01);
    // further depth is further in the depth buffer
    float farPt[3];
    for (int i = 0; i < 3; ++i) farPt[i] = float(q.pose.m[i][3] - q.pose.m[i][2] * 0.1);
    double cf[4];
    Apply(mvpL, farPt, cf);
    CHECK(cf[2] / cf[3] > cl[2] / cl[3]);
    // too close to the eyes: not drawn
    const handcut::Hand close = OpenHand(0, -0.05, 0.03);
    handmesh::Build(close, head, m);
    CHECK(!handmesh::Place(m, eyes, 0.04, q));
}

}  // namespace

// Turns p by `rad` about the unit axis through `at` (Rodrigues).
void Turn(float p[3], const float at[3], const double axis[3], double rad) {
    const double v[3] = {p[0] - at[0], p[1] - at[1], p[2] - at[2]};
    const double c = std::cos(rad), s = std::sin(rad), d = axis[0] * v[0] + axis[1] * v[1] + axis[2] * v[2];
    const double x[3] = {axis[1] * v[2] - axis[2] * v[1], axis[2] * v[0] - axis[0] * v[2], axis[0] * v[1] - axis[1] * v[0]};
    for (int i = 0; i < 3; ++i) p[i] = float(at[i] + v[i] * c + x[i] * s + axis[i] * d * (1 - c));
}

// How far joint j's matrix turns things (degrees), and how far it moves the point q (metres).
double Angle(const handskin::Bones &b, int j) {
    const float *m = b.m[j];
    const double s = std::cbrt(m[0] * (m[5] * m[10] - m[6] * m[9]) - m[1] * (m[4] * m[10] - m[6] * m[8]) + m[2] * (m[4] * m[9] - m[5] * m[8]));
    const double tr = (m[0] + m[5] + m[10]) / s;
    return std::acos(std::clamp((tr - 1) / 2, -1.0, 1.0)) * 180 / M_PI;
}

void TestModels() {
    // the default first (HANDS_VIEW_MODEL=asset), each found by its name, nothing else
    CHECK(handasset::kModels >= 2 && !std::strcmp(handasset::kModel[0].name, "asset"));
    for (int k = 0; k < handasset::kModels; ++k) {
        CHECK(handmodels::Find(handasset::kModel[k].name) == k && handmodels::Generation(k) == 0);
        CHECK(&handmodels::Hand(k, true) == &handasset::kModel[k].hands[1] && !std::strcmp(handmodels::Name(k), handasset::kModel[k].name));
    }
    CHECK(handmodels::Find("capsules") == -1 && handmodels::Find("") == -1);
    // a number that isn't a model's stands for the default
    CHECK(&handmodels::Hand(-1, false) == &handasset::kModel[0].hands[0] && &handmodels::Hand(1000, false) == &handasset::kModel[0].hands[0]);
    for (int model = 0; model < handasset::kModels; ++model)
        for (bool right : {false, true}) {
            const handasset::Hand &a = handasset::kModel[model].hands[right];
            // every vertex's weights add up, on WebXR's joints; every triangle's corners exist
            bool ok = a.verts > 0 && a.tris > 0;
            for (int i = 0; i < a.verts && ok; ++i) {
                int sum = 0;
                for (int k = 0; k < 4; ++k) sum += a.weights[4 * i + k], ok = ok && a.joints[4 * i + k] < handskin::kJoints;
                ok = ok && sum == 255;
            }
            for (int i = 0; i < 3 * a.tris && ok; ++i) ok = a.idx[i] < a.verts;
            CHECK(ok);
            // each fingertip's joint at the end of its finger: the mesh reaches at most 14 mm
            // past it (generic-hand's sit about a centimetre in) and not 3 mm short of it
            for (int f = 0; f < 5; ++f) {
                const int tip = f ? 4 + 5 * f : 4, distal = tip - 1;
                double d[3], n = 0, reach = -1;
                for (int i = 0; i < 3; ++i) d[i] = a.bind[tip][i] - a.bind[distal][i], n += d[i] * d[i];
                for (int i = 0; i < a.verts; ++i) {
                    int w = 0;
                    for (int k = 0; k < 4; ++k) w += a.joints[4 * i + k] == distal || a.joints[4 * i + k] == tip ? a.weights[4 * i + k] : 0;
                    if (w <= 127) continue;
                    float p[3];
                    handskin::BindVertex(model, right, i, p);
                    double along = 0;
                    for (int k = 0; k < 3; ++k) along += (p[k] - a.bind[tip][k]) * d[k] / std::sqrt(n);
                    reach = std::max(reach, along);
                }
                CHECK(reach > -0.003 && reach < 0.014);
            }
            // the side's own hand, not the other mirrored: (index knuckle - wrist) x (little knuckle
            // - wrist) points out of a right hand's palm and a left one's back, and the thumb's tip
            // sits in front of the palm (it opposes the fingers; 5-7 cm in every model's bind pose)
            const float *w = a.bind[0], *ix = a.bind[6], *lt = a.bind[21], *th = a.bind[4];
            const double u[3] = {ix[0] - w[0], ix[1] - w[1], ix[2] - w[2]}, v[3] = {lt[0] - w[0], lt[1] - w[1], lt[2] - w[2]};
            const double nrm[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
            const double len = std::sqrt(nrm[0] * nrm[0] + nrm[1] * nrm[1] + nrm[2] * nrm[2]);
            const double front = ((th[0] - w[0]) * nrm[0] + (th[1] - w[1]) * nrm[1] + (th[2] - w[2]) * nrm[2]) / len;
            CHECK((right ? front : -front) > 0.02);
        }
}

void TestSkin(int model) {
    for (bool right : {false, true}) {
        // how much the model's fingers want thickening: measured on the mesh, within bounds, once
        const double full = handskin::Fullness(model, right);
        CHECK(full >= 0.85 && full <= 1.4);
        CHECK(handskin::Fullness(model, right) == full);
        // the model's own pose: every matrix the identity, every vertex where it was
        handskin::Bones b;
        const handcut::Hand bind = handskin::BindHand(model, right);
        CHECK(handskin::Pose(model, bind, b));
        CHECK(b.model == model);
        double worst = 0;
        for (int j = 0; j < handskin::kJoints; ++j)
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 4; ++c) worst = std::max(worst, std::fabs(b.m[j][r * 4 + c] - (r == c ? 1.0 : 0.0)));
        CHECK(worst < 1e-4);
        NEAR(b.scale, 1, 1e-4);
        double moved = 0;
        for (int i = 0; i < handskin::Vertices(model, right); ++i) {
            float p[3], q[3];
            handskin::BindVertex(model, right, i, p);
            handskin::Skin(right, b, i, q);
            moved = std::max(moved, double(std::hypot(p[0] - q[0], p[1] - q[1], p[2] - q[2])));
        }
        CHECK(moved < 1e-4);

        // moved and turned whole, and 20% bigger: the model follows, scaled
        handcut::Hand big = bind;
        const double axis[3] = {0.48, 0.6, 0.64};
        const float origin[3] = {0, 0, 0};
        for (auto &p : big.p) {
            Turn(p, origin, axis, 1.1);
            for (int i = 0; i < 3; ++i) p[i] = p[i] * 1.2f + (i == 2 ? -0.5f : 0.1f);
        }
        CHECK(handskin::Pose(model, big, b));
        NEAR(b.scale, 1.2, 1e-3);
        double off = 0;
        for (int i = 0; i < handskin::Vertices(model, right); i += 7) {
            float p[3], q[3];
            handskin::BindVertex(model, right, i, p);
            Turn(p, origin, axis, 1.1);
            for (int k = 0; k < 3; ++k) p[k] = p[k] * 1.2f + (k == 2 ? -0.5f : 0.1f);
            handskin::Skin(right, b, i, q);
            off = std::max(off, double(std::hypot(p[0] - q[0], p[1] - q[1], p[2] - q[2])));
        }
        CHECK(off < 1e-3);
        NEAR(b.width, 1.2, 1e-3);

        // a broader hand: the bind pose stretched 20% across the palm (index to little knuckle)
        // and nothing along it. The skin widens with it, palm and fingers, and keeps its length.
        {
            const float *w0 = bind.p[0], *ix = bind.p[5], *lt = bind.p[17], *md = bind.p[9];
            double ac[3] = {lt[0] - ix[0], lt[1] - ix[1], lt[2] - ix[2]}, fw[3] = {md[0] - w0[0], md[1] - w0[1], md[2] - w0[2]};
            const double ff = fw[0] * fw[0] + fw[1] * fw[1] + fw[2] * fw[2];
            const double af = (ac[0] * fw[0] + ac[1] * fw[1] + ac[2] * fw[2]) / ff;
            for (int i = 0; i < 3; ++i) ac[i] -= af * fw[i];   // square to the palm's length
            const double an = std::sqrt(ac[0] * ac[0] + ac[1] * ac[1] + ac[2] * ac[2]);
            for (double &c : ac) c /= an;
            auto Across = [&](const float p[3]) {
                return (p[0] - w0[0]) * ac[0] + (p[1] - w0[1]) * ac[1] + (p[2] - w0[2]) * ac[2];
            };
            handcut::Hand broad = bind;
            for (auto &p : broad.p) {
                const double a = Across(p);
                for (int i = 0; i < 3; ++i) p[i] += float(0.2 * a * ac[i]);
            }
            CHECK(handskin::Pose(model, broad, b));
            CHECK(b.width > 1.15 * b.scale && b.width < 1.25 * b.scale);
            CHECK(b.scale > 0.97 && b.scale < 1.1);
            // each finger's own girth, not just its knuckle moved over: its first bone's matrix
            // stretches across the palm about 20% (a skinny model's fingers fill out)
            for (int j : {7, 12, 17, 22}) {
                const float *m = b.m[j];
                double v[3];
                for (int r = 0; r < 3; ++r) v[r] = m[r * 4] * ac[0] + m[r * 4 + 1] * ac[1] + m[r * 4 + 2] * ac[2];
                const double grew = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
                CHECK(grew > 1.12 && grew < 1.25);
            }
            // thickened to taste: every bone 1.3 times as thick round its axis, along it the same,
            // and every joint where it was
            const handasset::Hand &mh = handmodels::Hand(model, right);
            handskin::Bones t;
            CHECK(handskin::Pose(model, broad, t, 1.3));
            for (int j = 0; j < handskin::kJoints; ++j) {
                // across the model's bone: square to it (toward its next joint) in the bind pose
                const float *b0 = mh.bind[j], *b1 = mh.bind[j < 24 ? j + 1 : j];
                double d[3] = {b1[0] - b0[0], b1[1] - b0[1], b1[2] - b0[2]}, x[3];
                const double dn = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) + 1e-12;
                const double along = (ac[0] * d[0] + ac[1] * d[1] + ac[2] * d[2]) / (dn * dn);
                for (int i = 0; i < 3; ++i) x[i] = ac[i] - along * d[i];
                double a[3], c[3];
                for (int r = 0; r < 3; ++r) {
                    a[r] = b.m[j][r * 4] * x[0] + b.m[j][r * 4 + 1] * x[1] + b.m[j][r * 4 + 2] * x[2];
                    c[r] = t.m[j][r * 4] * x[0] + t.m[j][r * 4 + 1] * x[1] + t.m[j][r * 4 + 2] * x[2];
                }
                const double before = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
                const double after = std::sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
                if (j == 7 || j == 12 || j == 17 || j == 22) NEAR(after / before, 1.3, 1e-3);   // across the finger
                float p[3], q[3], o[3];
                for (int i = 0; i < 3; ++i) p[i] = mh.bind[j][i];
                for (int r = 0; r < 3; ++r) {
                    q[r] = b.m[j][r * 4 + 3], o[r] = t.m[j][r * 4 + 3];
                    for (int i = 0; i < 3; ++i) q[r] += b.m[j][r * 4 + i] * p[i], o[r] += t.m[j][r * 4 + i] * p[i];
                }
                CHECK(std::hypot(q[0] - o[0], q[1] - o[1], q[2] - o[2]) < 1e-5);   // the joint stays put
            }
            // out of range: held to 2.5, not refused
            handskin::Bones most;
            CHECK(handskin::Pose(model, broad, t, 9) && handskin::Pose(model, broad, most, 2.5));
            CHECK(!std::memcmp(t.m, most.m, sizeof t.m));
        }

        // the index finger bent 60 degrees at its middle joint (MediaPipe 6): its last two bones
        // (the model's index intermediate, distal and tip joints, 7-9) turn that much, nothing else
        handcut::Hand bent = bind;
        const float *pip = bind.p[6];
        double ax[3];
        {
            const double d[3] = {bind.p[7][0] - pip[0], bind.p[7][1] - pip[1], bind.p[7][2] - pip[2]};
            const double a[3] = {bind.p[17][0] - bind.p[5][0], bind.p[17][1] - bind.p[5][1], bind.p[17][2] - bind.p[5][2]};
            // the bending axis: across the palm, square to the bone
            const double k = (a[0] * d[0] + a[1] * d[1] + a[2] * d[2]) / (d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            for (int i = 0; i < 3; ++i) ax[i] = a[i] - k * d[i];
            const double n = std::sqrt(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]);
            for (double &v : ax) v /= n;
        }
        for (int j : {7, 8}) Turn(bent.p[j], pip, ax, 60 * M_PI / 180);
        CHECK(handskin::Pose(model, bent, b));
        for (int j = 0; j < handskin::kJoints; ++j) {
            const double a = Angle(b, j);
            if (j >= 7 && j <= 9) NEAR(a, 60, 2);   // a bind pose's twisted finger rolls a little
            else CHECK(a < 0.5);
        }
        // a vertex of the index fingertip went with it (most of its weight on the last bones: MRTK2's
        // share some with the one before); one of the little finger's stayed
        const handasset::Hand &a = handmodels::Hand(model, right);
        int tipV = -1, littleV = -1;
        for (int i = 0; i < a.verts; ++i) {   // its weight on the index's last bones, or all on the little finger's
            int index = 0, little = 0;
            for (int k = 0; k < 4; ++k) {
                const int j = a.joints[4 * i + k], w = a.weights[4 * i + k];
                index += j >= 8 && j <= 9 ? w : 0, little += j >= 22 && j <= 24 ? w : 0;
            }
            if (index >= 200 && tipV < 0) tipV = i;
            if (little == 255 && littleV < 0) littleV = i;
        }
        CHECK(tipV >= 0 && littleV >= 0);
        if (tipV >= 0 && littleV >= 0) {
            float p[3], q[3];
            handskin::BindVertex(model, right, tipV, p), handskin::Skin(right, b, tipV, q);
            CHECK(std::hypot(p[0] - q[0], p[1] - q[1], p[2] - q[2]) > 0.01);
            handskin::BindVertex(model, right, littleV, p), handskin::Skin(right, b, littleV, q);
            CHECK(std::hypot(p[0] - q[0], p[1] - q[1], p[2] - q[2]) < 1e-4);
        }
    }
    // left and right: the same pose mirrored gives the mirrored hand (the model's two hands
    // aren't one mirrored mesh, so compare their extents and middles)
    for (const char *pose : {"open", "fist", "pinch"}) {
        handskin::Bones b[2];
        double lo[2][3], hi[2][3], mid[2][3];
        for (int right = 0; right < 2; ++right) {
            const double side = right ? 1 : -1, at[3] = {0.1 * side, -0.2, -0.4}, palm[3] = {-0.3 * side, 0.2, 1},
                         up[3] = {0.2 * side, 1, -0.2};
            handcut::Hand h;
            CHECK(handskin::DemoPose(pose, right, at, palm, up, 0, h) && h.right == bool(right));
            CHECK(handskin::Pose(model, h, b[right]));
            const int n = handskin::Vertices(model, right);
            for (int i = 0; i < 3; ++i) lo[right][i] = 1e9, hi[right][i] = -1e9, mid[right][i] = 0;
            for (int v = 0; v < n; ++v) {
                float q[3];
                handskin::Skin(right, b[right], v, q);
                for (int i = 0; i < 3; ++i) {
                    const double x = i == 0 ? q[i] * side : q[i];   // the left hand flipped across x = 0
                    lo[right][i] = std::min(lo[right][i], x), hi[right][i] = std::max(hi[right][i], x), mid[right][i] += x / n;
                }
            }
            // the model's thumb and index tips where the tracked ones are
            for (int k : {4, 8}) {
                const int j = handskin::kFromMediaPipe[k];
                const float *m = b[right].m[j];
                float tip[3];
                const handcut::Hand bh = handskin::BindHand(model, right);
                for (int r = 0; r < 3; ++r)
                    tip[r] = m[r * 4] * bh.p[k][0] + m[r * 4 + 1] * bh.p[k][1] + m[r * 4 + 2] * bh.p[k][2] + m[r * 4 + 3];
                NEAR(std::hypot(tip[0] - h.p[k][0], tip[1] - h.p[k][1], tip[2] - h.p[k][2]), 0, 1e-4);
            }
        }
        for (int i = 0; i < 3; ++i) {
            NEAR(lo[0][i], lo[1][i], 0.008), NEAR(hi[0][i], hi[1][i], 0.008);
            NEAR(mid[0][i], mid[1][i], 0.005);
        }
    }
    // a degenerate hand: no pose
    handcut::Hand flat;
    for (auto &p : flat.p) p[0] = p[1] = p[2] = 0;
    handskin::Bones b;
    CHECK(!handskin::Pose(model, flat, b));
}

// A demo pose of that side, mirrored across x = 0 for the left (as --snapshot draws them).
handcut::Hand Demo(const char *pose, bool right) {
    const double side = right ? 1 : -1, at[3] = {0.1 * side, -0.2, -0.4}, palm[3] = {-0.3 * side, 0.2, 1}, up[3] = {0.2 * side, 1, -0.2};
    handcut::Hand h;
    CHECK(handskin::DemoPose(pose, right, at, palm, up, 0, h));
    return h;
}

double Dist(const float a[3], const float b[3]) { return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]); }

void TestRobot() {
    const handrobot::Mesh &m = handrobot::Model();
    // the mesh: every triangle's corners exist, every vertex on a segment, fixed to an end, with a
    // material and a unit normal; about as many triangles as the models (it draws once, they twice)
    CHECK(!m.v.empty() && m.idx.size() % 3 == 0 && m.v.size() < 65536);
    bool ok = true;
    for (uint16_t i : m.idx) ok = ok && i < m.v.size();
    int mats[4] = {};
    for (const handrobot::Vertex &v : m.v) {
        ok = ok && v.seg >= 0 && v.seg < handrobot::kSegs && v.seg == std::floor(v.seg) && (v.end == 0 || v.end == 1);
        ok = ok && v.mat >= 0 && v.mat <= 3 && std::fabs(std::hypot(v.n[0], v.n[1], v.n[2]) - 1) < 1e-3;
        if (v.mat >= 0 && v.mat <= 3) ++mats[int(v.mat)];
    }
    CHECK(ok);
    for (int k = 0; k < 4; ++k) CHECK(mats[k] > 0);
    std::printf("robot: %zu vertices, %zu triangles\n", m.v.size(), m.idx.size() / 3);
    CHECK(m.idx.size() / 3 < 4500);
    // its normals point out: away from its segment's bone line (shells, joints) for most vertices
    // of the fingers
    int out = 0, fingers = 0;
    for (const handrobot::Vertex &v : m.v)
        if (v.seg >= 4 && v.mat == handrobot::kShell) ++fingers, out += v.p[0] * v.n[0] + v.p[1] * v.n[1] > -1e-6;
    CHECK(out > 0.97 * fingers);

    for (const char *pose : {"open", "fist", "pinch", "point", "spread"}) {
        handrobot::Bones b[2];
        handcut::Hand h[2];
        for (int right = 0; right < 2; ++right) {
            h[right] = Demo(pose, right);
            CHECK(handrobot::Pose(h[right], b[right]));
            const handcut::Hand &hh = h[right];
            // each segment starts at its joint, along its bone
            for (int k = 0; k < handrobot::kSegs; ++k) {
                const float *s = b[right].seg[k];
                const float o[3] = {s[3], s[7], s[11]};
                NEAR(Dist(o, hh.p[handrobot::kFrom[k]]), 0, 1e-5);
                const float L = Dist(hh.p[handrobot::kTo[k]], hh.p[handrobot::kFrom[k]]);
                NEAR(s[12] * b[right].scale, L, 1e-4);
                // its z axis toward its end joint
                double along = 0;
                for (int i = 0; i < 3; ++i) along += s[i * 4 + 2] / b[right].scale * (hh.p[handrobot::kTo[k]][i] - o[i]) / L;
                NEAR(along, 1, 1e-4);
            }
            // every vertex within its bone's length along it (a ball pokes out behind its joint),
            // and the fingertips' furthest reach at the tracked tips
            double worstPast = -1, worstBehind = -1, tipOff[5] = {1, 1, 1, 1, 1};
            for (const handrobot::Vertex &v : m.v) {
                const int k = int(v.seg);
                if (k == 0) continue;
                float p[3];
                handrobot::Place(b[right], v, p);
                const float *a = hh.p[handrobot::kFrom[k]], *e = hh.p[handrobot::kTo[k]];
                const double L = Dist(a, e);
                double along = 0;
                for (int i = 0; i < 3; ++i) along += (p[i] - a[i]) * (e[i] - a[i]) / L;
                worstPast = std::max(worstPast, along - L);
                worstBehind = std::max(worstBehind, -along);
                if (k == 3 || (k >= 6 && (k - 6) % 3 == 0)) {
                    const int f = k == 3 ? 0 : 1 + (k - 6) / 3;
                    tipOff[f] = std::min(tipOff[f], Dist(p, e));
                }
            }
            CHECK(worstPast < 1e-4);
            CHECK(worstBehind < 0.0115);   // the thumb's base ball, 10.8 mm
            for (double d : tipOff) CHECK(d < 0.0012);
        }
        // the left hand is the right one mirrored, vertex for vertex
        double off = 0;
        for (const handrobot::Vertex &v : m.v) {
            float l[3], r[3];
            handrobot::Place(b[0], v, l), handrobot::Place(b[1], v, r);
            off = std::max(off, double(std::hypot(l[0] + r[0], l[1] - r[1], l[2] - r[2])));
        }
        CHECK(off < 1e-5);
        // rigid: in a pose with the same bone lengths as the open hand, each segment's vertices keep
        // their distances to each other
        if (!std::strcmp(pose, "fist")) {
            handrobot::Bones open;
            CHECK(handrobot::Pose(Demo("open", true), open));
            double worst = 0;
            for (size_t i = 0; i < m.v.size(); i += 5)
                for (size_t j = i + 1; j < m.v.size(); j += 37) {
                    if (m.v[i].seg != m.v[j].seg || m.v[i].seg < 4) continue;   // the fingers (the thumb's lengths differ)
                    float a0[3], a1[3], c0[3], c1[3];
                    handrobot::Place(open, m.v[i], a0), handrobot::Place(open, m.v[j], a1);
                    handrobot::Place(b[1], m.v[i], c0), handrobot::Place(b[1], m.v[j], c1);
                    worst = std::max(worst, std::fabs(Dist(a0, a1) - Dist(c0, c1)));
                }
            CHECK(worst < 1e-5);
        }
        // the palm's side: its glowing dot toward the palm, the knuckles' line on the back; the
        // fingertips' pads on the palm side of the open hand, the thumb's facing the index
        for (int right = 0; right < 2; ++right) {
            const handcut::Hand &hh = h[right];
            double palm[3];
            {
                const double side = right ? 1 : -1, raw[3] = {-0.3 * side, 0.2, 1};
                const double n = std::sqrt(raw[0] * raw[0] + raw[1] * raw[1] + raw[2] * raw[2]);
                for (int i = 0; i < 3; ++i) palm[i] = raw[i] / n;
            }
            for (const handrobot::Vertex &v : m.v) {
                if (v.mat != handrobot::kAccent) continue;
                float p[3];
                handrobot::Place(b[right], v, p);
                const double toward = (p[0] - hh.p[0][0]) * palm[0] + (p[1] - hh.p[0][1]) * palm[1] + (p[2] - hh.p[0][2]) * palm[2];
                const double z = v.p[2] + v.end * handrobot::ReferenceLength(0);   // on the reference hand
                if (v.seg == 0 && z > 0.035 && z < 0.08 && std::fabs(v.p[1]) > 0.01) CHECK(v.p[1] > 0 ? toward > 0.008 : toward < -0.008);
                if (!std::strcmp(pose, "open") && v.seg >= 6 && (int(v.seg) - 6) % 3 == 0) {
                    const float *tip = hh.p[handrobot::kTo[int(v.seg)]];
                    CHECK((p[0] - tip[0]) * palm[0] + (p[1] - tip[1]) * palm[1] + (p[2] - tip[2]) * palm[2] > 0);
                }
            }
        }
        if (!std::strcmp(pose, "pinch")) {
            // the thumb's pad and the index's: their middles within 15 mm (they meet)
            for (int right = 0; right < 2; ++right) {
                double c[2][3] = {};
                int n[2] = {};
                for (const handrobot::Vertex &v : m.v) {
                    if (v.mat != handrobot::kAccent || (v.seg != 3 && v.seg != 6)) continue;
                    const int w = v.seg == 6;
                    float p[3];
                    handrobot::Place(b[right], v, p);
                    for (int i = 0; i < 3; ++i) c[w][i] += p[i];
                    ++n[w];
                }
                CHECK(n[0] > 0 && n[1] > 0);
                if (n[0] && n[1]) NEAR(std::hypot(c[0][0] / n[0] - c[1][0] / n[1], c[0][1] / n[0] - c[1][1] / n[1], c[0][2] / n[0] - c[1][2] / n[1]), 0, 0.015);
            }
        }
    }
    // a longer finger: its shells' ends stay as they are (only the middle stretches), the tip at the tip
    {
        handcut::Hand h = Demo("open", true), longer = h;
        for (int j : {7, 8})
            for (int i = 0; i < 3; ++i) longer.p[j][i] += 0.2f * (h.p[7][i] - h.p[6][i]);
        handrobot::Bones a, b;
        CHECK(handrobot::Pose(h, a) && handrobot::Pose(longer, b));
        const double stretch = 0.2 * Dist(h.p[7], h.p[6]);
        double startMoved = 0, endOff = 0;
        for (const handrobot::Vertex &v : m.v)
            if (v.seg == 5) {
                float p[3], q[3];
                handrobot::Place(a, v, p), handrobot::Place(b, v, q);
                if (v.end == 0) startMoved = std::max(startMoved, Dist(p, q));
                else endOff = std::max(endOff, std::fabs(Dist(p, q) - stretch));
            }
        CHECK(startMoved < 1e-5);
        CHECK(endOff < 1e-5);
    }
    // a degenerate hand: no pose
    handcut::Hand flat;
    for (auto &p : flat.p) p[0] = p[1] = p[2] = 0;
    handrobot::Bones b;
    CHECK(!handrobot::Pose(flat, b));
}

// handhold.h: blending between frames, holding a lost hand, refusing a jump
handcut::Hand HeldHand(double x, double y = 0, double z = -0.4, bool flipped = false) {
    handcut::Hand h{};
    h.right = true;
    for (int j = 0; j < 21; ++j) h.p[j][0] = float(x), h.p[j][1] = float(y + 0.01 * j), h.p[j][2] = float(z);
    // a palm: the wrist, the index knuckle up, the little knuckle beside it (flipped: the other side)
    h.p[5][1] = float(y + 0.08), h.p[17][1] = float(y + 0.07);
    h.p[17][0] = float(x + (flipped ? -0.06 : 0.06));
    for (int j : {0, 9, 13}) h.p[j][1] = float(y + (j ? 0.08 : 0));
    return h;
}

double PalmX(const handcut::Hand *h) {
    double p[3];
    h->Palm(p);
    return p[0];
}

// A hand moving steadily, its every frame predicted exactly to when it's drawn: the drawn hand is
// where the hand is on every display frame, whether frames come slower than the display or as fast
// (it never stands still for a frame and catches up after), and between frames it moves with them.
void TestHoldMoving() {
    const int64_t ms = 1'000'000;
    struct Rates { double trackHz, displayHz; };
    for (const Rates r : {Rates{30, 90}, Rates{60, 90}, Rates{60, 72}, Rates{60, 60}, Rates{90, 90}, Rates{60, 120}}) {
        handhold::Params k;
        handhold::Side s;
        const double speed = 1.0;   // m/s along x
        const int64_t start = 1000 * ms;
        double worst = 0;
        int still = 0;
        double lastX = 0;
        for (int tick = 0; tick < int(r.displayHz); ++tick) {
            const int64_t now = start + int64_t(tick * 1e9 / r.displayHz);
            const uint64_t frame = 1 + uint64_t((now - start) / 1e9 * r.trackHz + 1e-6);
            handcut::Hand h = HeldHand(speed * (now - start) / 1e9);
            h.v[0] = float(speed);
            const handcut::Hand *d = s.Update(&h, frame, now, k);
            if (!d || tick < 10) {
                if (d) lastX = PalmX(d);
                continue;
            }
            worst = std::max(worst, std::fabs(PalmX(d) - PalmX(&h)));
            still += PalmX(d) - lastX < 1e-4;
            lastX = PalmX(d);
        }
        const bool ok = worst < 1e-3 && still == 0;
        if (!ok) std::printf("  %.0f Hz tracking, %.0f Hz display: %.1f mm behind at worst, %d frames standing still\n", r.trackHz, r.displayHz, worst * 1e3, still);
        CHECK(ok);
    }
}

// A still palm, its index finger curling steadily, frames at the tracking's rate with the finger where
// it was when each was taken (fingers aren't predicted): the drawn fingertip moves on every display
// frame, whether a frame came on it or not. Until 2026-12-13 it stood still on each tick a frame was
// taken (the fade started from nothing), so at 60 Hz on 90 it moved on one tick in three.
void TestHoldFingers() {
    const int64_t ms = 1'000'000;
    struct Rates { double trackHz, displayHz; };
    for (const Rates r : {Rates{60, 90}, Rates{30, 90}, Rates{60, 120}, Rates{90, 90}, Rates{60, 60}}) {
        handhold::Params k;
        handhold::Side s;
        const double rate = 0.1;   // m/s the fingertip moves
        const int64_t start = 1000 * ms;
        std::vector<double> steps;
        double lastZ = 0;
        bool have = false;
        for (int tick = 0; tick < int(r.displayHz); ++tick) {
            const int64_t now = start + int64_t(tick * 1e9 / r.displayHz);
            const uint64_t frame = 1 + uint64_t((now - start) / 1e9 * r.trackHz + 1e-6);
            handcut::Hand h = HeldHand(0.0);
            h.v[0] = h.v[1] = h.v[2] = 0;
            h.captureNs = start + int64_t((frame - 1) * 1e9 / r.trackHz);
            h.p[8][2] += float(rate * (frame - 1) / r.trackHz);   // where it was when the frame was taken
            const handcut::Hand *d = s.Update(&h, frame, now, k);
            if (!d) continue;
            if (have && tick > 10) steps.push_back(d->p[8][2] - lastZ);
            lastZ = d->p[8][2], have = true;
        }
        const double perTick = rate / r.displayHz;
        int stalls = 0;
        for (double st : steps) stalls += st < 0.2 * perTick;
        if (stalls) std::printf("  fingers, %.0f Hz tracking, %.0f Hz display: %d of %zu ticks stood still\n", r.trackHz, r.displayHz, stalls, steps.size());
        CHECK(!steps.empty() && stalls == 0);
    }
}

// handflow: the fingers carried on about the palm between frames.
void TestFlow() {
    const int64_t ms = 1'000'000;
    handflow::Params k;
    auto hand = [](double tipZ, int64_t captureNs) {
        handcut::Hand h = HeldHand(0.0);
        h.v[0] = h.v[1] = h.v[2] = 0;
        h.id = 7, h.captureNs = captureNs;
        h.p[8][2] += float(tipZ);
        return h;
    };
    // two frames 16.7 ms apart, the fingertip 0.2 m/s: carried on at that rate from the frame's usual age
    {
        handflow::Flow f;
        const int64_t c0 = 1000 * ms, c1 = c0 + 16'700'000, age = 10 * ms;
        f.Take(hand(0, c0), c0 + age, false, k);
        f.Take(hand(0.2 * 0.0167, c1), c1 + age, true, k);
        const handcut::Hand h1 = hand(0.2 * 0.0167, c1);
        NEAR(f.At(h1, c1 + age, k).p[8][2], h1.p[8][2], 1e-6);   // as it was, when it's taken
        NEAR(f.At(h1, c1 + age + 11 * ms, k).p[8][2] - h1.p[8][2], 0.2 * 0.011, 1e-5);   // a tick on
        NEAR(f.At(h1, c1 + age + 80 * ms, k).p[8][2] - h1.p[8][2], 0.2 * k.maxLeadMs / 1e3, 1e-5);   // no further than maxLeadMs
        NEAR(f.At(h1, c1 + age + 11 * ms, k).p[0][2], h1.p[0][2], 1e-7);   // the palm's joints not moved
        CHECK(f.Moving(c1 + age + 11 * ms, k));
        CHECK(!f.Moving(c1 + age + 30 * ms, k));
    }
    // a still finger's jitter (1 mm a second) isn't carried on; a jump taken, or another hand, gives no rate
    {
        handflow::Flow f;
        const int64_t c0 = 1000 * ms, c1 = c0 + 16'700'000;
        f.Take(hand(0, c0), c0, false, k);
        f.Take(hand(0.001 * 0.0167, c1), c1, true, k);
        NEAR(f.At(hand(0.001 * 0.0167, c1), c1 + 11 * ms, k).p[8][2], hand(0.001 * 0.0167, c1).p[8][2], 1e-9);
        CHECK(!f.Moving(c1 + 5 * ms, k));
        f.Take(hand(0.01, c1 + 16'700'000), c1 + 16'700'000, false, k);
        CHECK(!f.Moving(c1 + 20 * ms, k));
        handcut::Hand other = hand(0.02, c1 + 33'400'000);
        other.id = 8;
        f.Take(other, c1 + 33'400'000, true, k);
        CHECK(!f.Moving(c1 + 40 * ms, k));
    }
}

void TestHold() {
    handhold::Params k;
    handhold::Side s;
    const int64_t ms = 1'000'000;
    int64_t t = 1000 * ms;
    uint64_t frame = 1;
    // first seen: drawn on the second frame that agrees
    handcut::Hand a = HeldHand(0.0);
    CHECK(!s.Update(&a, frame, t, k));
    a = HeldHand(0.01), t += 33 * ms, ++frame;
    const handcut::Hand *d = s.Update(&a, frame, t, k);
    CHECK(d && std::fabs(PalmX(d) - PalmX(&a)) < 1e-6);
    // a new frame 3 cm on: the jump to it fades by exp(-elapsed / palmFadeMs), counted from the tick before,
    // so the tick it's taken on already shows some of it
    const auto left = [&](double s) { return std::exp(-s * 1000 / k.palmFadeMs); };   // (the palm's part)
    handcut::Hand b = HeldHand(0.04);
    t += 33 * ms, ++frame;
    d = s.Update(&b, frame, t, k);
    NEAR(PalmX(d) - PalmX(&b), (PalmX(&a) - PalmX(&b)) * left(0.033), 1e-6);
    CHECK(PalmX(d) > PalmX(&a) && PalmX(d) < PalmX(&b));
    CHECK(s.blending(t + 10 * ms));
    d = s.Update(&b, frame, t + 16 * ms, k);
    NEAR(PalmX(d) - PalmX(&b), (PalmX(&a) - PalmX(&b)) * left(0.049), 1e-6);
    d = s.Update(&b, frame, t + 60 * ms, k);
    NEAR(PalmX(d), PalmX(&b), 1e-4);
    CHECK(!s.blending(t + 60 * ms));
    const double drawnB = PalmX(d);
    t += 60 * ms;
    // a frame taken while the hand moves on as it's predicted (the same frame, further each tick): the drawn
    // hand moves with it from the start, only the jump to it shrinking
    handcut::Hand m = HeldHand(0.06);
    t += 33 * ms, ++frame;
    d = s.Update(&m, frame, t, k);
    const double jump = PalmX(d) - PalmX(&m);   // where it's drawn, against the new frame
    NEAR(jump, (drawnB - PalmX(&m)) * left(0.033), 1e-6);
    for (int i = 1; i <= 3; ++i) {
        const handcut::Hand ahead = HeldHand(0.06 + 0.005 * i);   // 5 mm a tick
        d = s.Update(&ahead, frame, t + 8 * i * ms, k);
        NEAR(PalmX(d) - PalmX(&ahead), jump * left(0.008 * i), 1e-5);
    }
    d = s.Update(&m, frame, t + 70 * ms, k);
    NEAR(PalmX(d), PalmX(&m), 1e-4);
    const double drawnM = PalmX(d);
    t += 70 * ms;
    // one misread frame 80 cm off: not drawn, the hand held where it was drawn; the next one back on the
    // track is
    handcut::Hand wild = HeldHand(0.86), c = HeldHand(0.07);
    t += 33 * ms, ++frame;
    d = s.Update(&wild, frame, t, k);
    NEAR(PalmX(d), drawnM, 1e-6);
    CHECK(s.frozen() && s.jumps == 1);
    t += 33 * ms, ++frame;
    s.Update(&c, frame, t, k);
    CHECK(!s.frozen());
    t += 80 * ms;
    d = s.Update(&c, frame, t, k);
    NEAR(PalmX(d), PalmX(&c), 1e-4);
    // the palm turned over in one frame: a misreading too
    handcut::Hand over = HeldHand(0.05, 0, -0.4, true);
    t += 33 * ms, ++frame;
    d = s.Update(&over, frame, t, k);
    CHECK(s.frozen() && s.jumps == 2);
    // a real move far away (two frames agreeing): drawn there on the second, straight there
    handcut::Hand far1 = HeldHand(1.2), far2 = HeldHand(1.21);   // (146 ms since the last frame taken)
    t += 33 * ms, ++frame;
    s.Update(&far1, frame, t, k);
    t += 33 * ms, ++frame;
    d = s.Update(&far2, frame, t, k);
    CHECK(!s.frozen());
    NEAR(PalmX(d), PalmX(&far2), 1e-6);
    // fast but steady (5 m/s, 16.5 cm a frame): followed frame by frame
    handcut::Hand fast = far2;
    bool kept = true;
    for (int i = 0; i < 5; ++i) {
        fast = HeldHand(1.21 - 0.165 * (i + 1));
        t += 33 * ms, ++frame;
        s.Update(&fast, frame, t, k);
        kept = kept && !s.frozen();
    }
    CHECK(kept);
    // lost: held still for holdS, then gone
    t += 100 * ms;
    const double lastX = PalmX(s.Update(&fast, frame, t, k));
    t += 33 * ms, ++frame;
    d = s.Update(nullptr, frame, t, k);
    CHECK(d && s.frozen() && s.holds == 1);
    NEAR(PalmX(d), lastX, 1e-6);
    d = s.Update(nullptr, frame, t + int64_t(k.holdS * 1000 - 50) * ms, k);
    CHECK(d);
    // back within the hold, 30 cm away: drawn there on the second frame, without sweeping across
    handcut::Hand back1 = HeldHand(lastX + 0.3), back2 = HeldHand(lastX + 0.31);
    t += 500 * ms, ++frame;
    d = s.Update(&back1, frame, t, k);
    NEAR(PalmX(d), lastX, 1e-6);
    t += 33 * ms, ++frame;
    d = s.Update(&back2, frame, t, k);
    NEAR(PalmX(d), PalmX(&back2), 1e-6);
    // lost past the hold: nothing
    t += 33 * ms, ++frame;
    s.Update(nullptr, frame, t, k);
    CHECK(!s.Update(nullptr, frame, t + int64_t(k.holdS * 1000 + 50) * ms, k));
    // a reset (a controller taken up): gone at once, and a hand seen after starts afresh
    s.Update(&back2, ++frame, t + 4000 * ms, k);
    s.Reset();
    CHECK(!s.Update(nullptr, frame, t + 4010 * ms, k));
}

// A bundled model as a model file's.
modelfile::Model AsFile(int model) {
    modelfile::Model m;
    m.info.name = handasset::kModel[model].name;
    for (int side = 0; side < 2; ++side) {
        const handasset::Hand &a = handasset::kModel[model].hands[side];
        modelfile::Hand &h = m.hands[side];
        m.hasHand[side] = true;
        h.pos.assign(a.pos, a.pos + a.verts * 3), h.nrm.assign(a.nrm, a.nrm + a.verts * 3);
        h.joints.assign(a.joints, a.joints + a.verts * 4), h.weights.assign(a.weights, a.weights + a.verts * 4);
        h.idx.assign(a.idx, a.idx + a.tris * 3);
        std::memcpy(h.bind, a.bind, sizeof h.bind);
    }
    return m;
}

// A person's own models (handmodels.h), from a folder of model files: the ones that may be drawn
// get numbers after the bundled ones and keep them, and a changed file replaces its model.
void TestOwnModels() {
    const std::string dir = "build/tests/avatars-" + std::to_string(getpid());
    mkdir("build", 0755), mkdir("build/tests", 0755);
    CHECK(mkdir(dir.c_str(), 0755) == 0);
    std::string err, log;
    CHECK(handmodels::Scan(dir + "/none", log) == 0 && handmodels::Scan(dir, log) == 0 && log.empty());
    CHECK(handmodels::Count() == handasset::kModels);
    const int babylon = handmodels::Find("babylon"), godot = handmodels::Find("godot");
    CHECK(babylon > 0 && godot > 0);
    modelfile::Model one = AsFile(babylon);
    one.hasHand[0] = false;
    const std::vector<uint8_t> good = modelfile::Write(AsFile(babylon));
    std::vector<uint8_t> bad = good;
    bad[bad.size() - 2] = 0xff;   // a triangle's corner far past the vertices
    const auto put = [&](const char *file, const std::vector<uint8_t> &bytes) {
        FILE *f = std::fopen((dir + "/" + file).c_str(), "wb");
        CHECK(f && std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size());
        if (f) std::fclose(f);
    };
    put("my-hands.ftmodel", good);
    put("broken.ftmodel", bad);
    put("one-hand.ftmodel", modelfile::Write(one));
    put("robot.ftmodel", good);            // names the program has already
    put("asset.ftmodel", good);
    put("Bad Name.ftmodel", good);
    put("notes.txt", good);                // not a model file by its name
    CHECK(handmodels::Scan(dir, log) == 1);
    CHECK(handmodels::Count() == handasset::kModels + 1);
    const int own = handmodels::Find("my-hands");
    CHECK(own == handasset::kModels && handmodels::Generation(own) == 1 && !std::strcmp(handmodels::Name(own), "my-hands"));
    CHECK(handmodels::Find("broken") == -1 && handmodels::Find("one-hand") == -1 && handmodels::Find("notes") == -1);
    CHECK(handmodels::Find("robot") == -1 && handmodels::Find("asset") == 0);
    for (const char *why : {"broken.ftmodel: a triangle", "one-hand.ftmodel: it doesn't have both hands", "robot.ftmodel: not a name",
                            "asset.ftmodel: not a name", "Bad Name.ftmodel: not a name"})
        if (log.find(why) == std::string::npos) ++g_fail, std::printf("handview_test.cpp: FAILED: no \"%s\" in: %s\n", why, log.c_str());
    CHECK(!handmodels::NameOk("") && !handmodels::NameOk("capsules") && !handmodels::NameOk("../x") && !handmodels::NameOk(std::string(32, 'a')) &&
          handmodels::NameOk(std::string(31, 'a')) && handmodels::NameOk("my_hands-2"));
    // it is posed as the model it was written from
    for (bool right : {false, true}) {
        const handcut::Hand h = handskin::BindHand(godot, right);
        handskin::Bones a, b;
        CHECK(handskin::Pose(babylon, h, a) && handskin::Pose(own, h, b) && b.model == own);
        CHECK(!std::memcmp(a.m, b.m, sizeof a.m) && handskin::Vertices(own, right) == handskin::Vertices(babylon, right));
    }
    TestSkin(own);
    // nothing changed: nothing read again, nothing said again
    log.clear();
    CHECK(handmodels::Scan(dir, log) == 0 && log.empty() && handmodels::Generation(own) == 1);
    // the file changed: the same number, the new model, a new generation
    put("my-hands.ftmodel", modelfile::Write(AsFile(godot)));
    CHECK(handmodels::Scan(dir, log) == 1 && handmodels::Find("my-hands") == own && handmodels::Generation(own) == 2);
    CHECK(handskin::Vertices(own, true) == handskin::Vertices(godot, true) && handmodels::Count() == handasset::kModels + 1);
    // changed into something the format refuses, or gone: the model stays as it was
    put("my-hands.ftmodel", bad);
    CHECK(handmodels::Scan(dir, log) == 0 && handmodels::Generation(own) == 2 && handskin::Vertices(own, true) == handskin::Vertices(godot, true));
    for (const char *file : {"my-hands", "broken", "one-hand", "robot", "asset", "Bad Name"}) unlink((dir + "/" + file + ".ftmodel").c_str());
    unlink((dir + "/notes.txt").c_str());
    CHECK(rmdir(dir.c_str()) == 0);
    CHECK(handmodels::Scan(dir, log) == 0 && handmodels::Find("my-hands") == own);
    // the folder: FT_AVATARS_DIR, else the data home's
    setenv("FT_AVATARS_DIR", "/somewhere", 1);
    CHECK(handmodels::Folder() == "/somewhere");
    unsetenv("FT_AVATARS_DIR"), setenv("XDG_DATA_HOME", "/data", 1);
    CHECK(handmodels::Folder() == "/data/frametop/avatars");
    unsetenv("XDG_DATA_HOME"), setenv("HOME", "/home/me", 1);
    CHECK(handmodels::Folder() == "/home/me/.local/share/frametop/avatars");
}

// A camera hand's picture moved along between frames (handglide.h): a hand moving steadily, seen 60
// times a second and shown at 90 Hz, is on the glass where it was a steady time before each vsync's
// photons, whichever vsync its frame first made; a still hand isn't moved, a jump isn't carried on, and
// the move is bounded.
void TestGlide() {
    handglide::Glide g;
    const double v = 0.8;   // m/s along x
    const int64_t frameNs = 16'666'667, vsyncNs = 11'111'111, latencyNs = 45'000'000;
    double worst = 0;
    int64_t shownCap = 0, nextFrame = 0;
    for (int64_t vs = 5; vs < 60; ++vs) {
        const int64_t photon = vs * vsyncNs;
        // the newest frame whose picture is up for these photons: seen at least latencyNs before them
        while (nextFrame * frameNs + latencyNs <= photon) {
            const int64_t cap = nextFrame * frameNs + 1;
            const double p[3] = {v * cap / 1e9, 1, -0.4};
            const int64_t first = (cap + latencyNs + vsyncNs - 1) / vsyncNs * vsyncNs;   // the first vsync it makes
            g.Frame(p, cap, first);
            shownCap = cap, ++nextFrame;
        }
        if (vs < 15) continue;   // its speed and lag followed for a while
        double d[3];
        g.Shift(shownCap, photon, d);
        const double at = v * shownCap / 1e9 + d[0], want = v * ((photon - g.lagS * 1e9) / 1e9);
        worst = std::max(worst, std::fabs(at - want));
        CHECK(std::fabs(d[1]) < 1e-9 && std::fabs(d[2]) < 1e-9);
    }
    CHECK(worst < 0.0005);   // within half a millimetre of an even path, against up to 9 mm unmoved
    // Steady 0.6 m/s motion with 59.73 Hz camera frames on a 90 Hz
    // display. Occasionally miss one display slot or redraw an exposure.
    handglide::Glide sweep;
    double previous = 0, peak = 0;
    auto captured = [](int n) { return 960'000'000LL + int64_t(n * 1e9 / 59.73); };
    for (int tick = 0, n = 0; tick < 900; ++tick) {
        const int64_t photon = 1'000'000'000LL + int64_t(tick) * 1'000'000'000 / 90;
        auto draw = [&](int64_t cap) {
            const double p[3] = {cap * .6e-9, 0, -.4};
            sweep.Frame(p, cap, photon);
        };
        while (captured(n) + 35'000'000 + (n % 37 == 4 ? vsyncNs : 0) <= photon) draw(captured(n++));
        if (tick % 61 == 19) draw(sweep.captureNs);
        double delta[3];
        sweep.Shift(sweep.captureNs, photon, delta);
        double at = sweep.captureNs * .6e-9 + delta[0];
        if (tick >= 90) peak = std::max(peak, std::abs(at - previous - .6 / 90));
        previous = at;
    }
    CHECK(peak < .0005);
    const double stop[3] = {sweep.palm[0], 0, -.4};
    sweep.Frame(stop, sweep.captureNs + frameNs, sweep.captureNs + frameNs + latencyNs);
    CHECK(sweep.leadLimitS == handglide::kMaxLeadS);
    // A smooth sweep with a millimetre of alternating tracking error. Each picture
    // should pick up close to where the last one was heading, without falling behind.
    handglide::Glide noisy;
    double worstStep = 0;
    for (int n = 0; n < 60; ++n) {
        const int64_t cap = 1'000'000'000 + n * frameNs;
        const double x = .4 * n * frameNs / 1e9;
        const double p[3] = {x + (n % 2 ? .001 : -.001), 0, -.4};
        noisy.Frame(p, cap, cap + latencyNs);
        double by[3];
        noisy.Shift(cap, cap + latencyNs, by);
        const double error = p[0] + by[0] - x;
        if (n >= 10) {
            CHECK(std::abs(error) < .0006);
            worstStep = std::max(worstStep, std::abs(error - previous));
        }
        previous = error;
    }
    CHECK(worstStep < .001);
    // still: no move
    handglide::Glide s;
    const double a[3] = {0.1, 1, -0.4}, b[3] = {0.1002, 1, -0.4};
    s.Frame(a, 1'000'000'000, 1'045'000'000), s.Frame(b, 1'016'666'667, 1'061'000'000);
    double d[3];
    s.Shift(1'016'666'667, 1'080'000'000, d);
    CHECK(d[0] == 0 && d[1] == 0 && d[2] == 0);
    // a jump (tracking lost the hand and found it elsewhere): not carried on
    handglide::Glide j;
    const double far[3] = {0.4, 1, -0.4};
    j.Frame(a, 1'000'000'000, 1'045'000'000), j.Frame(far, 1'016'666'667, 1'061'000'000);
    j.Shift(1'016'666'667, 1'080'000'000, d);
    CHECK(d[0] == 0);
    // bounded: a picture shown long after its frame moves at most kMaxLeadS of the speed
    handglide::Glide f;
    const double c[3] = {0.1 + 0.8 / 60, 1, -0.4};
    f.Frame(a, 1'000'000'000, 1'045'000'000), f.Frame(c, 1'016'666'667, 1'061'666'667);
    f.Shift(1'016'666'667, 1'500'000'000, d);
    CHECK(d[0] > 0 && d[0] <= 0.8 * handglide::kMaxLeadS + 1e-9);
    f.Reset();
    f.Shift(1'016'666'667, 1'070'000'000, d);
    CHECK(d[0] == 0);
}

// When a drawn hand is seen and when to wake to draw it (handtiming.h), and the stages' line.
// The draws' time, followed: one stall moves it a step, not the stall's length, and it's back
// within a vsync's worth of draws; draws that stay slower are followed within a few.
void TestReady() {
    handtiming::Ready r;
    r.Add(0.2);   // a 200 ms hitch
    CHECK(r.s <= 0.004 + handtiming::Ready::kStepS + 1e-12);
    for (int i = 0; i < 30; ++i) r.Add(0.004);
    CHECK(r.s < 0.0047);
    for (int i = 0; i < 12; ++i) r.Add(0.010);   // the GPU busy with a game: 10 ms a draw from now on
    CHECK(r.s > 0.0097);
    const double before = r.s;
    r.Add(NAN), r.Add(-1);
    CHECK(r.s == before);
    // a still hand blends nothing: not drawn again for it
    handhold::Params k;
    handhold::Side side;
    const int64_t ms = 1'000'000;
    handcut::Hand h = HeldHand(0.1);
    side.Update(&h, 1, 1000 * ms, k), side.Update(&h, 2, 1033 * ms, k), side.Update(&h, 3, 1066 * ms, k);
    CHECK(!side.blending(1070 * ms));
}

void TestTiming() {
    const handtiming::Vsync v{0.002, 90, 0.010};   // 2 ms after a vsync, 11.1 ms frames, 10 ms to photons
    const double period = 1 / 90.0;
    // up 4 ms from now (and 3 ms to compose): the next vsync, 9.1 ms away
    NEAR(handtiming::NextVsync(v, 0.004), period - 0.002, 1e-9);
    NEAR(handtiming::Photons(v, 0.004), period - 0.002 + 0.010, 1e-9);
    // up 7 ms from now misses it: the one after
    NEAR(handtiming::NextVsync(v, 0.007), 2 * period - 0.002, 1e-9);
    // the latest start that makes a vsync: up 3 ms before it
    const double w = handtiming::Wake(v, 0.004, 0.002);
    NEAR(w + 0.004 + handtiming::kComposeS, period - 0.002, 1e-9);
    // not sooner than asked: the frame after
    NEAR(handtiming::Wake(v, 0.004, w + 0.001), w + period, 1e-9);
    // a draw that takes longer than a frame starts in time for a later vsync, never in the past
    CHECK(handtiming::Wake(v, 0.030, 0.002) >= 0.002);
    // woken kWakeEarlyS sooner, a tick that starts up to that much late still draws for that vsync
    const double w2 = handtiming::Wake(v, 0.004 + handtiming::kWakeEarlyS, 0.002);
    const handtiming::Vsync then{v.sinceS + w2 + 0.001, 90, 0.010};
    NEAR(w2 + 0.001 + handtiming::NextVsync(then, 0.004), w2 + 0.004 + handtiming::kWakeEarlyS + handtiming::kComposeS, 1e-9);

    handtiming::Stages st;
    const int64_t ms = 1'000'000;
    st.Read(100 * ms, 112 * ms, 113 * ms);
    st.Up(100 * ms, 114 * ms, 118 * ms, 130 * ms, 130 * ms);
    st.Up(100 * ms, 125 * ms, 129 * ms, 130 * ms, 141 * ms);   // up too late for the vsync it was drawn for
    st.Up(100 * ms, 125 * ms, 129 * ms, 152 * ms, 141 * ms);   // drawn for the vsync after the one it made
    const std::string line = st.Line();
    CHECK(line.find("tracking 12.0/12.0, read 1.0/1.0, drawn 4.0/4.0, photons 12.0/12.0, glass to glass 41.0/41.0") == 0);
    CHECK(line.find("1 late, 1 early") != std::string::npos);
    CHECK(st.Line().find("tracking -, read -") == 0);   // it started over
}

// The looks: every fingertip glows in ghost and solid; in quest only the thumb and index finger,
// and only as they close into a pinch with the index finger out, not in a fist.
// The camera hands (handcamera.h): which ring camera each calibrated one is, the room -> camera
// transform the shader uses (against calib's own projection), and the live command.
void TestCamera() {
    auto names = handcamera::RingNames(R"({"cameras": {"cameras": {"slam_left": {"ring": "cam0"}, "slam_right": {"ring": "cam1"},
                                           "upper_left": {"ring": "cam2"}}}, "names_swapped": false})");
    CHECK(names.size() == 3 && names["slam_left"] == "cam0" && names["slam_right"] == "cam1" && names["upper_left"] == "cam2");
    names = handcamera::RingNames(R"({"cameras": {"cameras": {"slam_left": {"ring": "cam0"}, "slam_right": {"ring": "cam1"}}},
                                      "names_swapped": true})");
    CHECK(names["slam_left"] == "cam1" && names["slam_right"] == "cam0");
    CHECK(handcamera::RingNames("not json").empty() && handcamera::RingNames("[1]").empty() && handcamera::RingNames("{}").empty());

    // a camera turned 30 degrees about y, off the head's centre; the head turned and moved in the room
    Camera c;
    c.width = 640, c.height = 480, c.fx = 270, c.fy = 271, c.cx = 318, c.cy = 242;
    c.k[0] = 0.05, c.k[1] = -0.01, c.k[2] = 0.002, c.k[3] = -0.0003;
    const double a = 30 * M_PI / 180;
    const double R[3][3] = {{std::cos(a), 0, std::sin(a)}, {0, 1, 0}, {-std::sin(a), 0, std::cos(a)}};
    std::memcpy(c.R, R, sizeof R);
    c.origin = {0.04, 0.01, -0.05};
    handcut::Mat head{};
    const double b = -50 * M_PI / 180;
    const double H[3][3] = {{std::cos(b), -std::sin(b), 0}, {std::sin(b), std::cos(b), 0}, {0, 0, 1}};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) head.m[i][j] = float(H[i][j]);
    head.m[0][3] = 0.3f, head.m[1][3] = 1.6f, head.m[2][3] = -0.2f;
    float to[16];
    handcamera::RoomToCamera(c, head, to);
    CHECK(to[3] == 0 && to[7] == 0 && to[11] == 0 && to[15] == 1);
    const float points[2][3] = {{0.1f, 1.4f, -0.6f}, {0.5f, 1.2f, -0.4f}};
    for (const float *p : points) {
        double cam[3];
        for (int r = 0; r < 3; ++r) cam[r] = to[r] * p[0] + to[4 + r] * p[1] + to[8 + r] * p[2] + to[12 + r];
        double depth = 0;
        const V2 want = c.project(handcamera::RoomToHead(head, p), &depth);
        const V2 got = c.project_cam({cam[0], cam[1], cam[2]});
        NEAR(cam[2], depth, 1e-5);
        NEAR(got[0], want[0], 1e-2);
        NEAR(got[1], want[1], 1e-2);
    }

    handcamera::Params p;
    CHECK(handcamera::Command("grow 10", p) && std::fabs(p.grow - 0.010f) < 1e-6);
    CHECK(handcamera::Command("grow 99", p) && std::fabs(p.grow - 0.030f) < 1e-6);
    CHECK(handcamera::Command("key off", p) && !p.key);
    CHECK(handcamera::Command("key 0.4 0.6", p) && p.key && p.keyLo == 0.4f && p.keyHi == 0.6f);
    CHECK(handcamera::Command("key 0.6 0.2", p) && p.keyHi > p.keyLo);
    CHECK(handcamera::Command("solid 6", p) && std::fabs(p.solid - 0.006f) < 1e-6);
    CHECK(handcamera::Command("solid off", p) && p.solid < 0);
    CHECK(handcamera::Command("solid 99", p) && std::fabs(p.solid - 0.015f) < 1e-6);
    CHECK(handcamera::Command("gain 2", p) && p.gain == 2.0f && handcamera::Gain(p, 0.1f) == 2.0f);
    CHECK(handcamera::Command("gain auto", p) && p.gain == 0);
    NEAR(handcamera::Gain(p, 0.31f), p.bright / 0.31f, 1e-5);
    CHECK(handcamera::Gain(p, 0.0f) == 4.0f && handcamera::Gain(p, 1.0f) == std::max(p.bright, 0.6f));
    CHECK(handcamera::Command("tint 1 0.5 3", p) && p.tint[1] == 0.5f && p.tint[2] == 2.0f);
    CHECK(handcamera::Command("bright 0.5", p) && p.bright == 0.5f && !handcamera::Command("edge 0.2", p));
    CHECK(handcamera::Command("soft 3", p) && std::fabs(p.soft - 0.003f) < 1e-6);
    CHECK(handcamera::Command("soft 99", p) && std::fabs(p.soft - 0.030f) < 1e-6);
    CHECK(handcamera::Command("wrist 0 25", p) && p.wrist[0] == 0 && std::fabs(p.wrist[1] - 0.025f) < 1e-6);
    CHECK(handcamera::Command("wrist 30 10", p) && p.wrist[1] > p.wrist[0]);   // it ends after it starts fading
    CHECK(handcamera::Command("wrist 40 900", p) && std::fabs(p.wrist[1] - 0.11f) < 1e-6);   // 11 cm at most
    CHECK(!handcamera::Command("wrist 10", p) && !handcamera::Command("soft", p));
    CHECK(!handcamera::Command("color on", p) && !handcamera::Command("grow", p) && !handcamera::Command("", p));
    // the colour cameras' pictures: off unless told (black and white lines up best), BT.601 over the whole range, as bright as they are
    CHECK(!p.colour && p.matrix == 601 && !p.tv && p.colourGain == 1 && p.lagMs == 0);
    CHECK(handcamera::Command("colour off", p) && !p.colour && handcamera::Command("colour on", p) && p.colour);
    CHECK(handcamera::Command("yuv 709 tv", p) && p.matrix == 709 && p.tv && !handcamera::Command("yuv 2020 tv", p) &&
          !handcamera::Command("yuv 601 wide", p) && !handcamera::Command("yuv 601", p));
    CHECK(handcamera::Command("cgain 1.5", p) && p.colourGain == 1.5f && handcamera::Command("lag -8", p) && p.lagMs == -8 &&
          handcamera::Command("lag 900", p) && p.lagMs == 50);
}

// A camera looking straight ahead from the head (640x480, a mild fisheye), the head at the room's origin.
handcamera::Cam AheadCamera() {
    handcamera::Cam c;
    c.name = "test", c.ring = 0;
    c.cal.width = 640, c.cal.height = 480, c.cal.fx = 270, c.cal.fy = 271, c.cal.cx = 318, c.cal.cy = 242;
    c.cal.k[0] = 0.05, c.cal.k[1] = -0.01;
    const double R[3][3] = {{1, 0, 0}, {0, -1, 0}, {0, 0, -1}};   // image x right, y down, the lens along -z
    std::memcpy(c.cal.R, R, sizeof R);
    c.cal.origin = {0, 0, 0};
    c.usable = 0.47 * 480;
    return c;
}

handcut::Mat NoTurn() {
    handcut::Mat m{};
    m.m[0][0] = m.m[1][1] = m.m[2][2] = 1;
    return m;
}

void TestCameraFit() {
    using namespace handcamera;
    const auto head = NoTurn();
    Cam cam = AheadCamera();
    char dir[] = "/tmp/ft-fit-XXXXXX";
    CHECK(mkdtemp(dir));
    std::string file = std::string(dir) + "/fit";
    Calibration fit(file);
    std::vector<handcut::Hand> hands(2);
    auto pose = [&](double z) {
        const double palm[] = {0., 0., z}, up[] = {0., 1., 0.};
        for (int side : {0, 1}) {
            const double at[] = {side ? .115 : -.115, -.124, -.42};
            CHECK(handskin::DemoPose("spread", side, at, palm, up, 0, hands[side]));
        }
    };
    pose(1);
    int64_t now = 1000000000;
    auto tick = [&] {
        now += 50000000;
        fit.Tick(now, true, true, now, head, hands);
    };
    fit.Tick(now, false, true, now, head, hands);
    CHECK(!fit.active());
    tick();
    CHECK(fit.stage == Calibration::Backs && !fit.accept[0] && !fit.accept[1]);  // palms cannot start
    pose(-1);
    tick();
    CHECK(fit.accept[0] == now && fit.accept[1] == now);
    hands[1].stereo = false;
    tick();
    CHECK(fit.accept[0] == now && !fit.accept[1]);
    hands[1].stereo = true;
    const int w = cam.cal.width, y0 = 100;
    auto hold = [&](bool backs) {
        const auto stage = fit.stage;
        for (int i = 0; i < 42 && fit.stage == stage; ++i) {
            // Each side's progress survives losing the other hand. Brief
            // interruptions on this side pause the hold instead of resetting it.
            hands[1].stereo = !backs || (i >= 10 && i % 4 != 0);
            tick();
            if (i == 14 && backs) CHECK(fit.current(0).done && !fit.current(1).done);
            for (int side : {0, 1}) {
                if (!fit.accept[side]) continue;
                const auto &h = hands[side];
                // Synthetic separated bright fingers with deliberately
                // different widths. No visible outline on the thumb.
                std::vector<uint8_t> rows(w * 300, 15);
                // No clear edges on the backs. Only two clean fingers
                // on the palms and only in the second camera.
                if (!backs) for (int j : {6, 10}) {
                    const auto a = See(cam, head, h.p[j]), b = See(cam, head, h.p[j+1]);
                    const double mx = (a.x + b.x) / 2, my = (a.y + b.y) / 2;
                    const double r = (side ? 1.12 : .85) * (handcut::JointRadius(j) + handcut::JointRadius(j+1)) * .54 * a.perM;
                    for (int y = int(my) - 10; y <= int(my) + 10; ++y)
                        for (int x = int(mx) - 10; x <= int(mx) + 10; ++x)
                            if (std::hypot(x + .5 - mx, y + .5 - my) <= r) rows.at((y-y0)*w+x) = 190;
                }
                auto &s = fit.current(side);
                s.Add(cam, head, h, {}, y0, .75, now);
                size_t count = s.lengths.size();
                s.Add(cam, head, h, rows, y0, .75, now);
                s.Add(cam, head, h, rows, y0, .75, now);
                CHECK(s.lengths.size() == count && s.widths[2].size() <= count);
            }
        }
    };
    hold(true);
    CHECK(fit.stage == Calibration::Palms && access(file.c_str(), F_OK) != 0);
    tick();
    CHECK(!fit.accept[0] && !fit.accept[1]);   // still backs
    pose(1);
    hold(false);
    CHECK(fit.stage == Calibration::Saved);
    const Pair saved = ReadFit(file);
    CHECK(saved[0].size.sane() && saved[1].size.sane());
    CHECK(saved[0].width[2] < .97 && saved[1].width[2] > 1.03);
    CHECK(saved[0].width[0] == 1);
    struct stat info{};
    CHECK(stat(file.c_str(), &info) == 0 && (info.st_mode & 0777) == 0600);
    // A light wall has the same luminance as the finger. Only its chroma
    // separates the two edges. With uniform chroma too, no width is valid.
    Cam colour = cam;
    colour.colour = true;
    std::vector<uint8_t> nv12(w * 300 * 3 / 2, 128);
    const auto &hand = hands[1];
    CHECK(!FingerWidth(colour, head, hand, 2, nv12, y0, .5));
    auto a = See(cam, head, hand.p[10]), b = See(cam, head, hand.p[11]);
    for (int y = 0; y < 150; ++y)
        for (int x = 0; x < w; x += 2)
            if (std::abs(x + 1 - (a.x + b.x) * .5) < 6) nv12[(300+y)*w+x+1] = 142;
    float ratio = FingerWidth(colour, head, hand, 2, nv12, y0, .5);
    CHECK(ratio > .72f && ratio < 1.3f);
    fit.Tick(now, false, false, now, head, hands);
    for (int i = 0; i < 30; ++i) tick();
    CHECK(!fit.active());
    for (auto &h : hands)
        for (auto &p : h.p)
            for (int j = 0; j < 3; ++j) p[j] *= .78f;
    tick();
    CHECK(!fit.active());
    for (int i = 0; i < 25; ++i) tick();
    CHECK(fit.mismatch && fit.stage == Calibration::Backs);
    now += 20000000000LL;
    tick();
    CHECK(!fit.active() && ReadFit(file)[0].width == saved[0].width);
    std::ofstream(file) << "camera-fit-1 0.08 0.06 0.9 0.9 9 1 1";
    CHECK(!ReadFit(file)[0].size.sane());
    unlink(file.c_str());
    rmdir(dir);
}

void TestCameraArm() {
    const auto head = NoTurn();
    const auto cam = AheadCamera();
    const double eye[3] = {};
    handcamera::Params look;
    auto h = OpenHand(0, 0, 0.45);
    std::fill_n(h.elbow, 3, 0.f);   // Quest, at the origin with no confidence
    auto surface = handcamera::WithArm(h, head, look);
    CHECK(surface.hasElbow && surface.elbow[1] < -0.06 && surface.elbow[2] < -0.29);
    CHECK(handcamera::Command("arm off", look) && !handcamera::WithArm(h, head, look).hasElbow);
    CHECK(handcamera::Command("arm on", look));
    CHECK(!handcamera::WithArm(OpenHand(0, 0, 0.14), head, look).hasElbow);
    // A bent wrist. Follow the reliable elbow rather than clipping the
    // forearm to a plane across the palm. No fade on the fingers.
    h.elbowConf = 1;
    h.elbow[0] = 0.17f, h.elbow[1] = -0.16f, h.elbow[2] = -0.4f;
    surface = handcamera::WithArm(h, head, look);
    CHECK(surface.elbow[0] > 0.06);
    handmesh::Mesh mesh;
    handcamera::Fit fit;
    handmesh::Build(surface, eye, mesh, look.wrist[1], &fit.width);
    handmesh::RoundHulls(mesh);
    int lo, hi;
    CHECK(handcamera::Score(cam, surface, head, look.grow, 0.03, &lo, &hi, 15, surface.elbow) > 0);
    float far = 0;
    for (size_t i = 0; i < mesh.v.size(); ++i) {
        const auto &v = mesh.v[i];
        if (i < mesh.hulls) CHECK(v.back == 0);
        far = std::max(far, v.back);
        float p[3];
        for (int k = 0; k < 3; ++k) p[k] = v.p[k] + look.grow * v.n[k];
        const auto spot = handcamera::See(cam, head, p);
        if (handcamera::Usable(cam, spot)) CHECK(spot.y >= lo && spot.y < hi);
    }
    NEAR(far, look.wrist[1], 1e-5);

    // A horizontal arm over black. The wrist is 56 mm high and the
    // forearm widens to 86 mm while drifting down 12 mm. The surface
    // should include both edges regardless of how the palm is rolled.
    auto horizontal = OpenHand(0, 0, .45);
    horizontal.p[9][1] = .0815f;
    horizontal.elbow[0] = .16f;
    horizontal.elbow[1] = 0;
    horizontal.elbow[2] = -.45f;
    std::vector<uint8_t> image(640 * 480, 8);
    for (int x = 318; x < 430; ++x) {
        const double t = (x - 318) / 96.;
        for (int y = 200; y < 290; ++y)
            if (std::abs(y - 242 - 7*t) <= 17 + 9*t) image[y*640 + x] = 158;
    }
    auto shape = handcamera::ArmHull(horizontal, head, {cam, image, 0, 480});
    CHECK(shape.v.size() == 16);
    if (shape.v.size() == 16) {
        const auto &a = shape.v[8], &b = shape.v[12];
        NEAR(std::abs(a[1] - b[1]), .086, .008);
        NEAR((a[1] + b[1]) * .5, -.012, .005);
        handmesh::Build(horizontal, eye, mesh, .16f, &fit.width, &shape);
        float top = 0, bottom = 0;
        for (const auto &v : mesh.v) if (v.back > .15f)
            top = std::max(top, v.p[1]), bottom = std::min(bottom, v.p[1]);
        CHECK(top > .024 && bottom < -.046);
    }
    // A cropped edge must not become a measurement.
    auto cropped = handcamera::ArmHull(horizontal, head, {cam, image, 0, 250});
    CHECK(cropped.v.size() == 16);
    if (cropped.v.size() == 16) NEAR(cropped.v[8][1] + cropped.v[12][1], 0, 1e-5);
    CHECK(handcamera::ArmHull(horizontal, head, {cam, {}, 0, 480}).v.empty());
}

void TestCameraRows() {
    // the rows taken of a camera's frame hold everything drawn of the hand: its surface, as fat as
    // it's drawn, to where the wrist ends. Near the lens, far, and off to the side.
    const handcamera::Cam c = AheadCamera();
    const handcut::Mat head = NoTurn();
    const double headPos[3] = {0, 0, 0};
    const float grow = 0.016f, back = 0.03f;
    const double at[][3] = {{0, -0.1, 0.4}, {0.02, -0.08, 0.16}, {-0.2, -0.05, 0.3}, {0.1, 0.1, 0.6}};
    int taller = 0, last = 0;
    for (const auto &a : at) {
        const handcut::Hand h = OpenHand(a[0], a[1], a[2]);
        int y0 = -1, y1 = -1;
        CHECK(handcamera::Score(c, h, head, grow, back, &y0, &y1) > 0);
        CHECK(y0 >= 0 && y1 <= c.cal.height && y1 > y0);
        handmesh::Mesh m;
        handmesh::Build(h, headPos, m, 0);
        bool held = !m.v.empty();
        double top = 1e9, bottom = -1e9;
        for (const handmesh::Vertex &v : m.v) {
            const float p[3] = {v.p[0] + v.n[0] * grow, v.p[1] + v.n[1] * grow, v.p[2] + v.n[2] * grow};
            const handcamera::Spot s = handcamera::See(c, head, p);
            if (!handcamera::Usable(c, s)) continue;   // outside the picture: the shader draws nothing from it
            top = std::min(top, s.y), bottom = std::max(bottom, s.y);
            held &= s.y >= y0 && s.y <= y1 - 1;
        }
        CHECK(held);
        // ...without taking the whole frame for a hand in the middle of it
        if (y0 > 0 && y1 < c.cal.height) CHECK(y1 - y0 < 2.2 * (bottom - top) + 12);
        if (&a == &at[1]) taller = y1 - y0;
        if (&a == &at[3]) last = y1 - y0;
    }
    CHECK(taller > 2 * last);   // a hand near the lens takes more rows
    // a hand behind the camera, or mostly out of the picture: not this camera's
    int y0 = 0, y1 = 0;
    CHECK(handcamera::Score(c, OpenHand(0, 0, -0.4), head, grow, back, &y0, &y1) < 0);
    CHECK(handcamera::Score(c, OpenHand(0.9, 0, 0.3), head, grow, back, &y0, &y1) < 0);
}

// What the shader does with a colour camera's Y, Cb, Cr (handcamerashader.h), with YuvToRgb's numbers.
void Rgb(const handcamera::Params &p, int y, int cb, int cr, float out[3]) {
    float range[3], k[4];
    handcamera::YuvToRgb(p, range, k);
    const float l = (y / 255.f - range[0]) * range[1], u = (cb / 255.f - 0.50196f) * range[2], v = (cr / 255.f - 0.50196f) * range[2];
    out[0] = l + k[0] * v, out[1] = l + k[1] * u + k[2] * v, out[2] = l + k[3] * u;
}

// A ring file as ft-camd writes it: `cams` (their name, sensor, node, format, flags and size set),
// two slots each. Frame n's Y rows hold their row's number (mod 251), its Cb,Cr rows 100 + theirs
// (mod 100), all plus n.
struct TestRing {
    std::string path;
    std::vector<uint8_t> bytes;
    fh_ring_hdr_t *hdr() { return reinterpret_cast<fh_ring_hdr_t *>(bytes.data()); }
    TestRing(const std::string &dir, std::vector<fh_ring_cam_t> cams) : path(dir + "/cam-ring") {
        size_t at = sizeof(fh_ring_hdr_t);
        for (fh_ring_cam_t &c : cams) {
            c.stride = c.width, c.nslots = 2, c.slot_offset = at;
            c.slot_bytes = (sizeof(fh_ring_slot_t) + size_t(c.stride) * (c.format == FH_FMT_NV12 ? c.height * 3 / 2 : c.height) + 63) & ~size_t(63);
            at += c.nslots * c.slot_bytes;
        }
        bytes.assign(at, 0);
        std::memcpy(hdr()->magic, FH_RING_MAGIC, 8);
        hdr()->version = FH_RING_VERSION, hdr()->header_bytes = sizeof(fh_ring_hdr_t), hdr()->ncams = uint32_t(cams.size()), hdr()->file_bytes = at;
        for (size_t i = 0; i < cams.size(); ++i) hdr()->cams[i] = cams[i];
    }
    // Frame n of camera i, taken at captureNs (the camera's clock) and dequeued at dequeuedNs; `whole`: finished.
    void Frame(int i, uint64_t n, uint64_t captureNs, uint64_t dequeuedNs, bool whole = true) {
        fh_ring_cam_t &c = hdr()->cams[i];
        auto *s = reinterpret_cast<fh_ring_slot_t *>(bytes.data() + c.slot_offset + (n % c.nslots) * c.slot_bytes);
        s->seq = whole ? 2 * n + 2 : 2 * n + 1, s->frame = n, s->capture_ns = captureNs, s->dqbuf_ns = dequeuedNs;
        uint8_t *px = reinterpret_cast<uint8_t *>(s + 1);
        for (uint32_t y = 0; y < c.height; ++y) std::memset(px + size_t(y) * c.stride, int((y + n) % 251), c.stride);
        if (c.format == FH_FMT_NV12)
            for (uint32_t r = 0; r < c.height / 2; ++r) std::memset(px + size_t(c.height + r) * c.stride, int(100 + (r + n) % 100), c.stride);
        if (n > c.latest) c.latest = n;
    }
    void Write() {
        FILE *f = std::fopen(path.c_str(), "wb");
        CHECK(f && std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size());
        if (f) std::fclose(f);
    }
};

fh_ring_cam_t RingCam(const char *name, const char *sensor, int node, bool colour, uint32_t w, uint32_t h) {
    fh_ring_cam_t c{};
    std::snprintf(c.name, sizeof c.name, "%s", name);
    std::snprintf(c.sensor, sizeof c.sensor, "%s", sensor);
    c.node = node, c.width = w, c.height = h;
    c.format = colour ? FH_FMT_NV12 : FH_FMT_GREY8, c.flags = colour ? FH_CAM_COLOR : 0;
    return c;
}

// ft-handview's GPU part, for the feed: what was uploaded where.
struct FakeGpu {
    struct Up {
        unsigned tex;
        int w, y0, y1, first;   // first: the first byte of the rows
        bool pairs;
    };
    std::vector<Up> ups;
    unsigned next = 1;
    unsigned CamTexture(int, int) { return next++; }
    unsigned CamTexture2(int, int) { return next++; }
    void Upload(unsigned tex, int w, int y0, int y1, const uint8_t *rows) { ups.push_back({tex, w, y0, y1, rows[0], false}); }
    void Upload2(unsigned tex, int w, int y0, int y1, const uint8_t *rows) { ups.push_back({tex, w, y0, y1, rows[0], true}); }
};

// A high-contrast pattern shifts between exposures. The colour sensor sees
// the reverse contrast, and its buffer starts at a different row.
// A hand coming to a lens starts from what's known about it (handlensfit.h), not from one match,
// and fades back to it rather than to zero: the jump between the two colour lenses (2026-12-12).
void TestLensHandoff() {
    using namespace handcamera;
    const Cam lens = AheadCamera();
    const Mat head = NoTurn();
    const auto hand = OpenHand(0, -.12, .4);
    ColourAlignmentHistory filter;
    Use frame;
    frame.camera = 4;
    int64_t stamp = 1'000'000'000;
    const int64_t tick = 16'666'667;
    const lensfit::Prior left{{4, -1}, .9}, right{{-2, 1}, .9};
    for (int i = 0; i < 30; ++i) filter.Update({{4, -1}, 1}, frame, 0, head, hand, stamp += tick, lens, 0, left);
    NEAR(filter.shift[0], 4, .05);
    CHECK(filter.velocityKnown);
    // to the other lens with no match yet: its own offset at once
    frame.camera = 5;
    auto v = filter.Update({}, frame, 0, head, hand, stamp += tick, lens, 0, right);
    NEAR(v[0], -2, 1e-9);
    NEAR(v[1], 1, 1e-9);
    // ...and its velocity starts at zero, not measured: no still-hand sample from it (handcamerafeed.h)
    CHECK(!filter.velocityKnown && norm(filter.velocity) == 0);
    // a stray first match moves it less than it would without
    frame.camera = 4;
    filter.Update({}, frame, 0, head, hand, stamp += tick, lens, 0, left);
    frame.camera = 5;
    v = filter.Update({{6, 1}, .5}, frame, 0, head, hand, stamp += tick, lens, 0, right);
    CHECK(std::abs(v[0] - -2) < 2);
    ColourAlignmentHistory bare;
    bare.Update({}, frame, 1, head, hand, stamp, lens, 0);
    frame.camera = 4;
    NEAR(bare.Update({{6, 1}, .5}, frame, 0, head, hand, stamp += tick, lens, 0)[0], 3, 1e-9);   // as before: half of it
    // matches stop: back to the lens's own offset, not to zero
    frame.camera = 5;
    for (int i = 0; i < 90; ++i) filter.Update({}, frame, 0, head, hand, stamp += tick, lens, 0, right);
    NEAR(filter.shift[0], -2, .05);
    NEAR(filter.shift[1], 1, .05);
    CHECK(filter.velocityKnown);
    // a tracking jump (8 cm in a frame) drops the velocity, and that zero isn't a still hand
    filter.Update({}, frame, 0, head, OpenHand(.08, -.12, .4), stamp += tick, lens, 0, right);
    CHECK(!filter.velocityKnown && norm(filter.velocity) == 0);
}

// `camera lensfit reset` before the colour module is known, with a file there: it might be another
// module's, so nothing is forgotten, nor the file removed; once known, both go.
void TestLensFitReset() {
    using namespace handcamera;
    char dir[] = "/tmp/handview-lensfit-XXXXXX";
    CHECK(mkdtemp(dir));
    LensFit fit;
    fit.file = std::string(dir) + "/colour-lens-fit";
    CHECK(lensfit::WriteFile(fit.file, "MOD-A", {{"rgb", "ir", {.001, 0}, {}, false}}));
    fit.lenses.Learn(4, 0, {1, 0}, .9, 1'000'000'000);
    std::string reply;
    bool forgot = false;
    CHECK(fit.Command("reset", {}, "", reply, &forgot));
    CHECK(reply.rfind("error", 0) == 0 && !forgot);
    CHECK(fit.lenses.pairs().count({4, 0}) == 1);
    CHECK(lensfit::ModuleOf(fit.file) == "MOD-A");
    CHECK(fit.Command("reset", {}, "MOD-A", reply, &forgot));
    CHECK(reply == "ok" && forgot);
    CHECK(fit.lenses.pairs().empty());
    CHECK(lensfit::ModuleOf(fit.file).empty());
    unlink(fit.file.c_str());
    rmdir(dir);
}

void TestRegistration() {
    using namespace handcamera;
    const Cam lens = AheadCamera();
    const Mat head = NoTurn();
    const auto hand = OpenHand(0, -.12, .4);
    const int w = lens.cal.width;
    std::vector<uint8_t> grey(w * 300), rgb(w * 260);
    const LumaPlane ir{lens, grey, 80, 380}, colour{lens, rgb, 100, 360};
    CHECK(RegisterColour(colour, ir, head, hand).strength == 0);
    auto pattern = [](int x, int y) {
        return (x / 11 + y / 17 + (x + y) / 13) % 2 ? 165 : 60;
    };
    for (int y = 80; y < 380; ++y)
        for (int x = 0; x < w; ++x) grey[(y - 80) * w + x] = pattern(x, y);
    for (int shift : {-4, -1, 0, 1, 4}) {
        for (int y = 100; y < 360; ++y)
            for (int x = 0; x < w; ++x) rgb[(y - 100) * w + x] = 255 - pattern(x - shift, y + shift / 2);
        const auto match = RegisterColour(colour, ir, head, hand);
        CHECK(match.strength > .9);
        const V2 d = match.offset;
        NEAR(d[0], shift, .55);
        NEAR(d[1], -shift / 2, .55);
    }
    // A steady hand at 30 Hz. Alternate two pixels around a constant bias.
    ColourAlignmentHistory filter;
    Use frame;
    frame.camera = 2;
    int64_t stamp = 1'000'000'000, tick = 33'333'333;
    double worst = 0;
    for (int i = 0; i < 30; ++i) {
        const V2 v = filter.Update({{i % 2 ? 4. : 0., 1}, 1}, frame, 0, head, hand, stamp += tick, lens, 0);
        if (i >= 10) worst = std::max(worst, std::abs(v[0] - 2));
    }
    CHECK(worst < .55);
    // Hold the real hand still over a panel. A 60 Hz estimate wandering either
    // side of it must not shake the overlay or drag colour across the mask,
    // even when the colour camera repeats a frame.
    {
        handglide::Glide glide;
        ColourAlignmentHistory alignment;
        Use rgbFrame;
        rgbFrame.camera = 2;
        double overlay = 0, lookup = 0;
        for (int i = 0; i < 60; ++i) {
            auto pose = hand;
            for (auto &p : pose.p) p[0] += i % 2 ? .00125f : -.00125f;
            double palm[3], by[3];
            pose.Palm(palm);
            const int64_t cap = 1'000'000'000 + i * 16'666'667LL;
            glide.Frame(palm, cap, cap + 40'000'000);
            glide.Shift(cap, cap + 51'000'000, by);
            overlay = std::max(overlay, std::abs(by[0]));
            if (i % 19 != 5) rgbFrame.dequeuedNs = cap + 6'000'000;
            rgbFrame.dequeueDeltaNs = rgbFrame.dequeuedNs - cap;
            lookup = std::max(lookup, norm(alignment.Update({}, rgbFrame, 0, head, pose, cap, lens, 0)));
        }
        CHECK(overlay < .00001 && lookup < .01);
    }
    // Lost evidence holds the offset even during a sweep. A strong zero
    // pulls it back, and a long absence of evidence lets it expire.
    const auto held = filter.shift;
    auto moving = hand;
    for (auto &p : moving.p) p[0] += .018f;
    NEAR(filter.Update({}, frame, 0, head, moving, stamp += tick, lens, 0)[0], held[0], .001);
    NEAR(filter.Update({}, frame, 0, head, hand, stamp += tick, lens, 0)[0], held[0], .001);
    CHECK(filter.Update({{}, 1}, frame, 0, head, hand, stamp += tick, lens, 0)[0] < held[0] - .1);
    for (int i = 0; i < 40; ++i) filter.Update({}, frame, 0, head, hand, stamp += tick, lens, 0);
    CHECK(norm(filter.shift) < .05);
    frame.camera = 3;
    NEAR(filter.Update({{4, 0}, 1}, frame, 0, head, hand, stamp += tick, lens, 0)[0], 4, .001);
    NEAR(filter.Update({{-3, 0}, 1}, frame, 1, head, hand, stamp += tick, lens, 0)[0], -3, .001);
    NEAR(filter.Update({}, frame, 1, head, hand, stamp += 200'000'000, lens, 0)[0], 0, .001);

    // A head translation moves the lookup even with a stationary hand.
    // The configured delivery delay must not count as additional motion.
    auto turned = head;
    turned.m[0][3] += .012f;
    frame.dequeueDeltaNs = 12'000'000;
    const auto predicted = filter.Update({}, frame, 1, turned, hand, stamp += tick, lens, 4);
    CHECK(predicted[0] < -1 && predicted[0] > -2.25);
    frame.dequeueDeltaNs = 4'000'000;
    NEAR(filter.Update({}, frame, 1, head, hand, stamp += tick, lens, 4)[0], 0, .001);

    // A 1 Hz sweep at 30 cm/s peak. Independently sample the actual
    // position at the 59.73 Hz tracking and nearest 60 Hz colour exposure.
    // The clocks drift through several half-frame boundaries. Lose matches
    // on the boundaries too, where a colour exposure is skipped.
    filter = {};
    auto sensor = lens;
    sensor.cal.fx = sensor.cal.fy = 500;
    auto x = [](double t) { return .3 * std::sin(2 * M_PI * t) / (2 * M_PI); };
    double squared = 0, maxStep = 0, prior = 0;
    int gaps = 0;
    for (int i = 0; i < 600; ++i) {
        const double t = i / 59.73;
        const int n = int(std::round(t * 60));
        const double tColour = n / 60.;
        const bool skipped = i && n > int(std::round((i - 1) * 60 / 59.73)) + 1;
        gaps += skipped;
        frame.dequeuedNs = 1'000'000'000 + std::llround(tColour * 1e9);
        frame.dequeueDeltaNs = std::llround((tColour - t) * 1e9);
        auto pose = hand;
        for (auto &p : pose.p) p[0] += float(x(t));
        const double truth = 3 + sensor.cal.fx * (x(tColour) - x(t)) / .4;
        const bool missing = skipped || (i > 0 && i * 7 % 20 < 3);
        const ColourMatch m{{truth + std::sin(i * 1.73), 1}, missing ? 0. : 1.};
        const V2 v = filter.Update(m, frame, 0, head, pose, 1'000'000'000 + std::llround(t * 1e9), sensor, 0);
        const double error = v[0] - truth;
        squared += error * error;
        maxStep = std::max(maxStep, std::abs(error - prior));
        prior = error;
    }
    std::printf("colour sweep: %d skips, %.3f px RMS, %.3f px worst error step\n", gaps, std::sqrt(squared / 600), maxStep);
    CHECK(gaps >= 2 && std::sqrt(squared / 600) < .5 && maxStep < 1);

    // Hold the hand still and turn the headset at 20 degrees/s.
    // Sample pairs of bright tracking frames at 90 Hz and an independent
    // 60 Hz colour stream. Compare against the pose at colour exposure.
    auto yaw = [&](double t) {
        auto pose = head;
        const double angle = t * 20 * M_PI / 180;
        pose.m[0][0] = pose.m[2][2] = std::cos(angle);
        pose.m[0][2] = std::sin(angle);
        pose.m[2][0] = -pose.m[0][2];
        return pose;
    };
    filter = {};
    double uncorrected = 0, corrected = 0;
    for (int i = 0; i < 60; ++i) {
        const double t = (3 * (i / 2) + i % 2) / 90.;
        const double rgbTime = std::round((t - .005) * 60) / 60 + .005;
        frame.dequeuedNs = 1'000'000'000 + std::llround(rgbTime * 1e9);
        frame.dequeueDeltaNs = std::llround((rgbTime - t) * 1e9);
        const auto shift = filter.Update({}, frame, 0, yaw(t), hand, 1'000'000'000 + std::llround(t * 1e9), sensor, 0);
        if (i < 6) continue;
        const double dx = See(sensor, yaw(rgbTime), hand.p[9]).x - See(sensor, yaw(t), hand.p[9]).x;
        uncorrected = std::max(uncorrected, std::abs(dx));
        corrected = std::max(corrected, std::abs(dx - shift[0]));
    }
    std::printf("head turn: %.3f px original, %.3f px corrected peak error\n", uncorrected, corrected);
    CHECK(uncorrected > 1 && corrected < .1);

    // A crop edge and a torn upload are not evidence of movement.
    CHECK(RegisterColour({lens, rgb, 100, 104}, ir, head, hand).strength == 0);
    rgb.pop_back();
    CHECK(RegisterColour(colour, ir, head, hand).strength == 0);
}

// The camera hands in colour: the colour module's pair in the ring, a colour frame read by when it
// was dequeued, and a hand drawn from the colour cameras when they have it, else from the tracking ones.
void TestCameraColour() {
    // Y, Cb, Cr -> RGB: grey stays grey, and the primaries come out as their standard says
    handcamera::Params p;
    float c[3];
    Rgb(p, 255, 128, 128, c);
    NEAR(c[0], 1, 2e-3), NEAR(c[1], 1, 2e-3), NEAR(c[2], 1, 2e-3);
    Rgb(p, 76, 85, 255, c);   // BT.601's red, the whole range
    NEAR(c[0], 1, 0.01), NEAR(c[1], 0, 0.01), NEAR(c[2], 0, 0.01);
    CHECK(handcamera::Command("yuv 709 tv", p));
    Rgb(p, 16, 128, 128, c);
    NEAR(c[0], 0, 2e-3), NEAR(c[1], 0, 2e-3), NEAR(c[2], 0, 2e-3);
    Rgb(p, 235, 128, 128, c);
    NEAR(c[0], 1, 2e-3), NEAR(c[1], 1, 2e-3), NEAR(c[2], 1, 2e-3);
    Rgb(p, 32, 240, 118, c);   // BT.709's blue, the TV range
    NEAR(c[0], 0, 0.012), NEAR(c[1], 0, 0.012), NEAR(c[2], 1, 0.012);

    char tmpl[] = "/tmp/handview-colour-XXXXXX";
    const std::string dir = mkdtemp(tmpl);
    // which of the pair is the left: the one on sensor ...001a, else the lower node
    {
        TestRing r(dir, {RingCam("cam0", "og01a1b 4-0060", 2, false, 640, 480), RingCam("color_video0", "imx616 0-0010", 0, true, 640, 480),
                         RingCam("color_video3", "imx616 0-001a", 3, true, 640, 480)});
        int left = -1, right = -1;
        CHECK(handcamera::ColourPair(r.hdr(), &left, &right) && left == 2 && right == 1);
        std::snprintf(r.hdr()->cams[2].sensor, sizeof r.hdr()->cams[2].sensor, "imx616 0-0036");
        CHECK(handcamera::ColourPair(r.hdr(), &left, &right) && left == 1 && right == 2);
        r.hdr()->cams[2].height = 320;   // not a pair
        CHECK(!handcamera::ColourPair(r.hdr(), &left, &right));
        r.hdr()->cams[2].height = 480, r.hdr()->cams[1].format = FH_FMT_GREY8;   // one alone: drawn from by both eyes
        CHECK(handcamera::ColourPair(r.hdr(), &left, &right) && left == -1 && right == 2);
        std::snprintf(r.hdr()->cams[2].sensor, sizeof r.hdr()->cams[2].sensor, "imx616 0-001a");
        CHECK(handcamera::ColourPair(r.hdr(), &left, &right) && left == 2 && right == -1);
        r.hdr()->cams[1].format = FH_FMT_NV12, r.hdr()->cams[0] = r.hdr()->cams[1];   // three
        CHECK(!handcamera::ColourPair(r.hdr(), &left, &right));
    }

    // the tracking camera's frame taken at T (its clock runs rawOff ahead) and dequeued at D; colour
    // frames dequeued 20 ms before and 9 ms after
    const int64_t T = 5'000'000'000, rawOff = 1000, D = T + 4'000'000;
    TestRing r(dir, {RingCam("cam0", "og01a1b 4-0060", 2, false, 640, 480), RingCam("color_video0", "imx616 0-0010", 0, true, 640, 480),
                     RingCam("color_video3", "imx616 0-001a", 3, true, 640, 480)});
    r.Frame(0, 1, T + rawOff, D);
    for (int i : {1, 2}) r.Frame(i, 1, 77, D - 20'000'000), r.Frame(i, 2, 99, D + 9'000'000);
    r.Write();
    handcamera::Ring ring;
    CHECK(ring.Check(r.path));
    std::vector<uint8_t> rows;
    int64_t at = 0, dq = 0;
    CHECK(ring.Read(0, T, rawOff, 10, 12, &rows, &at, &dq) && at == T && dq == D && rows.size() == 2 * 640 && rows[0] == 11 && rows[640] == 12);
    CHECK(ring.Read(0, T, rawOff, 0, 0, nullptr, &at) && !ring.Read(0, T + 13'000'000, rawOff, 0, 0, nullptr, &at));
    // the nearest by when it was dequeued: the one after; 25 ms earlier, the one before; neither within 25 ms of far off
    CHECK(ring.ReadColour(1, D, 100, 104, rows, &at) && at == D + 9'000'000 && rows.size() == 4 * 640 + 2 * 640);
    CHECK(rows[0] == 102 && rows[3 * 640] == 105 && rows[4 * 640] == 100 + 52 && rows[5 * 640] == 100 + 53);
    CHECK(ring.ReadColour(1, D - 25'000'000, 100, 104, rows, &at) && at == D - 20'000'000 && rows[0] == 101 && rows[4 * 640] == 100 + 51);
    CHECK(!ring.ReadColour(1, D + 40'000'000, 100, 104, rows, &at) && !ring.ReadColour(1, D - 50'000'000, 100, 104, rows, &at));
    // whole pairs of rows inside the picture, of a colour camera
    CHECK(!ring.ReadColour(1, D, 101, 104, rows, &at) && !ring.ReadColour(1, D, 100, 103, rows, &at) &&
          !ring.ReadColour(1, D, 478, 482, rows, &at) && !ring.ReadColour(1, D, 104, 104, rows, &at) && !ring.ReadColour(0, D, 100, 104, rows, &at));
    CHECK(ring.ReadColour(1, D, 478, 480, rows, &at) && rows[640 * 2] == 100 + (239 + 2) % 100);

    // In 90 Hz mode two bright frames arrive 11.1 ms apart. Both can
    // be inside the 12 ms window by the time the first pose is drawn.
    const int64_t next = 11'111'111;
    r.Frame(0, 2, T + rawOff + next, D + next);
    r.Write();
    CHECK(ring.Read(0, T, rawOff, 10, 12, &rows, &at, &dq) && at == T && dq == D && rows[0] == 11);
    CHECK(ring.Read(0, T + 2'000'000, rawOff, 0, 0, nullptr, &at, &dq) && at == T && dq == D);
    CHECK(ring.Read(0, T + 9'000'000, rawOff, 10, 12, &rows, &at) && at == T + next && rows[0] == 12);

    // The broker may see colour before the module's calibration is readable.
    // Simulate a late EEPROM at boot without accessing the headset.
    {
        const char *root = std::getenv("FRAME_JOB_DEVICE_ROOT");
        const std::string saved = root ? root : "";
        const bool hadRoot = root != nullptr;
        setenv("FRAME_JOB_DEVICE_ROOT", dir.c_str(), 1);
        handcamera::Feed boot;
        FakeGpu fake;
        boot.loaded = boot.params.colour = true;
        CHECK(boot.Ready(fake, T, dir) && !boot.HasColour());
        const auto sensor = dir + "/sys/devices/platform/soc@0/ac15000.cci/i2c-0/0-0050";
        std::filesystem::create_directories(sensor);
        std::filesystem::create_directories(dir + "/persist");
        std::ofstream(dir + "/persist/device_config.json") << "{}";
        std::ofstream(sensor + "/eeprom")
            << R"({"alignment_method":"test","cameras":[{"sourceCamera":"passthrough_left","width":640,"height":480},)"
               R"({"sourceCamera":"passthrough_right","width":640,"height":480}]})";
        CHECK(boot.Ready(fake, T + 2'000'000'000, dir) && boot.HasColour());
        CHECK(boot.cams.size() == 2);
        if (hadRoot) setenv("FRAME_JOB_DEVICE_ROOT", saved.c_str(), 1);
        else unsetenv("FRAME_JOB_DEVICE_ROOT");
        std::filesystem::remove_all(dir + "/sys");
        std::filesystem::remove_all(dir + "/persist");
    }

    // a hand ahead, which every camera sees: from the colour pair, its Y rows and the Cb,Cr rows that go with them
    handcamera::Feed feed;
    FakeGpu gpu;
    feed.loaded = true;
    feed.params.colour = true;   // HANDS_VIEW_COLOR=1
    for (int i = 0; i < 3; ++i) {
        handcamera::Cam cam = AheadCamera();
        cam.name = i == 0 ? "slam_left" : i == 1 ? "passthrough_right" : "passthrough_left", cam.ring = i, cam.colour = i > 0;
        feed.cams.push_back(cam);
        feed.tex.push_back(gpu.CamTexture(640, 480));
        feed.tex2.push_back(i > 0 ? gpu.CamTexture2(320, 240) : 0);
    }
    CHECK(feed.ring.Check(r.path) && feed.HasColour());
    const handcut::Hand h = OpenHand(0, -0.1, 0.4);
    const handcut::Mat head = NoTurn();
    handcamera::Use use[handcamera::kUses];
    CHECK(feed.Take(gpu, 0, h, head, T, rawOff, use) && feed.inColour == 1 && feed.missed == 0);
    CHECK(use[0].ok && use[1].ok && use[0].colour && use[1].colour && use[0].tex2 && use[0].tex2 != use[0].tex && use[0].gain == 1);
    CHECK(use[0].dequeueDeltaNs == 9'000'000 && use[1].dequeueDeltaNs == 9'000'000);
    CHECK(feed.cams[use[0].camera].colour && use[2].camera == 0);
    // keyed by the tracking camera's frame from then
    CHECK(use[2].ok && !use[2].colour && use[2].tex == feed.tex[0] && !use[3].ok && use[0].vivid == 1 && use[1].vivid == 1);
    CHECK(gpu.ups.size() == 5 && gpu.ups[4].tex == feed.tex[0] && !gpu.ups[0].pairs && gpu.ups[1].pairs && gpu.ups[0].tex == use[0].tex && gpu.ups[1].tex == use[0].tex2);
    const int y0 = gpu.ups[0].y0, y1 = gpu.ups[0].y1;
    CHECK(y0 % 2 == 0 && y1 % 2 == 0 && y1 > y0 && y1 <= 480 && use[0].rows[0] == y0 && use[0].rows[1] == y1);
    CHECK(gpu.ups[0].w == 640 && gpu.ups[0].first == (y0 + 2) % 251);
    CHECK(gpu.ups[1].w == 320 && gpu.ups[1].y0 == y0 / 2 && gpu.ups[1].y1 == y1 / 2 && gpu.ups[1].first == 100 + (y0 / 2 + 2) % 100);
    // This flat horizontal pattern gives no horizontal edge information.
    // A second tracking pose uses the same colour exposure while the palm
    // moves 6 mm to the right. Check that the lookup stays on that palm.
    {
        auto moved = h;
        for (auto &point : moved.p) point[0] += .006f;
        const auto &lens = feed.cams[use[0].camera];
        const auto before = handcamera::See(lens, head, h.p[9]).x + use[0].f[2];
        CHECK(feed.Take(gpu, 0, moved, head, T + next, rawOff, use));
        CHECK(use[0].dequeueDeltaNs == 9'000'000 - next);
        CHECK(feed.repeats == 1 && feed.lensChanges == 0);
        NEAR(handcamera::See(lens, head, moved.p[9]).x + use[0].f[2], before, .3);
        r.Frame(0, 2, T + rawOff + next, D + next, false);
        r.Write();
        CHECK(ring.Read(0, T + next, rawOff, 10, 12, &rows, &at) && at == T && rows[0] == 11);
    }
    // told to stay grey, or with no colour frame from then: from the tracking camera, as before
    for (int pass = 0; pass < 2; ++pass) {
        gpu.ups.clear();
        feed.inColour = 0;
        if (pass == 0) feed.params.colour = false;
        else feed.params.colour = true, feed.params.lagMs = 80;
        CHECK(feed.Take(gpu, 0, h, head, T, rawOff, use) && feed.inColour == 0 && feed.greyLate == pass && feed.greyOut == 0 && use[0].ok && !use[1].ok && !use[0].colour && !use[2].ok);
        CHECK(gpu.ups.size() == 1 && !gpu.ups[0].pairs && gpu.ups[0].tex == feed.tex[0]);
    }
    // the status line: grey for want of a colour frame, none in colour, says the colour cameras sent nothing
    CHECK(!std::strcmp(feed.ColourState(false), "the colour cameras sent nothing: Room View is off"));
    CHECK(!std::strcmp(feed.ColourState(true), "the colour cameras sent nothing"));
    feed.inColour = 1;
    CHECK(!std::strcmp(feed.ColourState(false), "the colour cameras run"));
    feed.params.colour = false;
    CHECK(!std::strcmp(feed.ColourState(false), "off"));
    feed.params.colour = true, feed.inColour = 0;
    // one a little late (41 ms off) is better than a grey flash
    feed.params.lagMs = 50, feed.vividAt[0] = INT64_MIN / 2;
    CHECK(feed.Take(gpu, 0, h, head, T, rawOff, use) && feed.inColour == 1 && use[0].colour && use[0].vivid == 1);
    feed.params.lagMs = 0;
    // a hand across the colour picture's edge is still drawn from it, with the tracking cameras' picture for the
    // rest of it; one past it is the tracking cameras'
    {
        const handcut::Hand past = OpenHand(0, -0.1, 0.4);
        for (int c : {1, 2}) feed.cams[c].usable = 1e-3;   // none of it in their picture
        gpu.ups.clear();
        CHECK(feed.Take(gpu, 1, past, head, T, rawOff, use) && !use[0].colour && feed.greyOut == 1 && feed.greyLate == 1);
        // ...and some of it: the point nearest the middle of their picture
        double off = 1e9;
        for (int j = 0; j < 21; ++j) {
            const handcamera::Spot s = handcamera::See(feed.cams[1], head, past.p[j]);
            off = std::min(off, std::hypot(s.x - feed.cams[1].cal.cx, s.y - feed.cams[1].cal.cy));
        }
        for (int c : {1, 2}) feed.cams[c].usable = off + 1;
        CHECK(feed.Take(gpu, 1, past, head, T, rawOff, use) && use[0].colour && use[2].ok && !use[2].colour);
        CHECK(use[0].vivid == 0);   // just after a grey picture of it: the colour fades in
        // a quarter second to come in (the same camera frames under a later name), and as long to go
        float &v = feed.vividNow[1];
        r.Frame(0, 1, T + 100'000'000 + rawOff, D + 100'000'000);
        for (int i : {1, 2}) r.Frame(i, 2, 99, D + 100'000'000);
        r.Write();
        CHECK(feed.ring.Check(r.path) && feed.Take(gpu, 1, past, head, T + 100'000'000, rawOff, use));
        NEAR(use[0].vivid, 0.4, 1e-5);
        CHECK(use[1].vivid == use[0].vivid && v == use[0].vivid);
        for (int c : {1, 2}) feed.cams[c].usable = 1e-3;
        CHECK(feed.Take(gpu, 1, past, head, T + 100'000'000, rawOff, use) && !use[0].colour && use[0].vivid == 1);
        for (int c : {1, 2}) feed.cams[c].usable = 1000;
        r.Frame(0, 1, T + rawOff, D);
        for (int i : {1, 2}) r.Frame(i, 2, 99, D + 9'000'000);
        r.Write();
        CHECK(feed.ring.Check(r.path));
    }
    // Replace the ring between draws, as when Camera Control switches to
    // night vision and back. A handoff must not change the user's choice.
    std::ofstream(dir + "/sides.json") << R"({"cameras":{"cameras":{"slam_left":{"ring":"cam0"}}}})";
    feed.colourW = 640, feed.colourH = 480;
    TestRing night(dir, {RingCam("cam0", "og01a1b 4-0060", 2, false, 640, 480)});
    night.Frame(0, 1, T + rawOff, D);
    int64_t tick = T;
    auto replace = [&](TestRing &source, bool colour) {
        unlink(source.path.c_str());
        source.Write();
        tick += 16'000'000;
        CHECK(feed.Ready(gpu, tick, dir) && feed.HasColour() == colour);
        CHECK(feed.Take(gpu, 0, h, head, T, rawOff, use) && use[0].colour == colour);
    };
    replace(night, false);
    CHECK(feed.params.colour);
    replace(r, true);
    CHECK(feed.SetLook("colour off"));
    CHECK(feed.Take(gpu, 0, h, head, T, rawOff, use) && !use[0].colour);
    replace(night, false);
    replace(r, false);
    CHECK(!feed.params.colour && feed.SetLook("colour on"));
    CHECK(feed.Ready(gpu, tick, dir) && feed.Take(gpu, 0, h, head, T, rawOff, use) && use[0].colour);
    unlink((dir + "/sides.json").c_str());
    // Both hands keep their tracking and colour planes even when the
    // camera ring and scratch buffer have moved on before the second draw.
    handcamera::SampleUploads staged[2];
    for (int side : {0, 1}) {
        CHECK(feed.Take(staged[side], side, h, head, T, rawOff, use));
        CHECK(use[0].colour && use[2].ok);
    }
    std::fill(feed.rows.begin(), feed.rows.end(), 0);
    for (const auto &pair : staged) {
        gpu.ups.clear();
        pair.Send(gpu);
        CHECK(gpu.ups.size() == 5 && gpu.ups[1].pairs && gpu.ups[1].first == 100 + (y0 / 2 + 2) % 100);
        CHECK(gpu.ups[4].first == (gpu.ups[4].y0 + 1) % 251);
    }
    // no tracking frame from then: nothing to place a colour one by, and nothing to draw
    CHECK(!feed.Take(gpu, 0, h, head, T + 40'000'000, rawOff, use) && feed.missed == 1);
    // a colour frame half written is passed over for the one before, if that's near enough
    r.Frame(1, 2, 99, D + 9'000'000, false), r.Frame(2, 2, 99, D + 9'000'000, false);
    r.Write();
    CHECK(feed.ring.Check(r.path));
    CHECK(feed.ring.ReadColour(1, D - 5'000'000, 100, 104, rows, &at) && at == D - 20'000'000 && !feed.ring.ReadColour(1, D + 9'000'000, 100, 104, rows, &at));

    // the ask: while the camera hands are on and one was drawn in the last minute
    feed.askFile = dir + "/color-fps.view";
    const int64_t s = 1'000'000'000;
    feed.Ask(100 * s, true, true);
    CHECK(handcamera::ReadFile(feed.askFile) == "60\n");
    unlink(feed.askFile.c_str());
    feed.Ask(100 * s + s / 2, true, false);   // (once a second)
    CHECK(access(feed.askFile.c_str(), F_OK) != 0);
    feed.Ask(159 * s, true, false);
    CHECK(handcamera::ReadFile(feed.askFile) == "30\n");
    feed.Ask(161 * s, true, false);
    CHECK(access(feed.askFile.c_str(), F_OK) != 0);
    feed.Ask(162 * s, true, true);
    feed.Ask(165 * s, true, false);
    CHECK(handcamera::ReadFile(feed.askFile) == "30\n");
    feed.Ask(165 * s + s / 4, true, true);   // resume without waiting a second
    CHECK(handcamera::ReadFile(feed.askFile) == "60\n");
    feed.Ask(166 * s, false, true);   // another model
    CHECK(access(feed.askFile.c_str(), F_OK) != 0);
    feed.Ask(167 * s, true, true);
    feed.params.colour = false;       // told to stay grey
    feed.Ask(168 * s, true, true);
    CHECK(access(feed.askFile.c_str(), F_OK) != 0);
    // Room View settles the colour module after the hands have started.
    // A partial update must keep the last good pair, including the stereo baseline.
    feed.cams[0].name = "slam_right";
    feed.params.colour = true;
    feed.alignment.serial = "test";
    feed.alignment.path = dir + "/history";
    auto write = [&](double x, const char *stereo) {
        std::ofstream(feed.alignment.path)
            << R"({"devices":[{"serialNumber":"test","recentHistoryFrontCams":[{"frontCam0FromPassthroughCam0Extrinsics":[)"
            << x << R"(,0,0,0,0,0,1]}],"recentHistoryStereo":[)" << stereo << "]}]}";
        feed.Colour(gpu);
    };
    const char *pair = R"({"passthroughCam0FromPassthroughCam1Extrinsics":[-0.064,0,0,0,0,0,1]})";
    write(.031, pair);
    NEAR(feed.cams[1].cal.origin[0], .031, 1e-8);
    NEAR(feed.cams[2].cal.origin[0], -.033, 1e-8);
    feed.alignment.applied -= std::chrono::seconds(1);   // even on a coarse filesystem clock
    write(.034, "0");
    NEAR(feed.cams[1].cal.origin[0], .031, 1e-8);
    NEAR(feed.cams[2].cal.origin[0], -.033, 1e-8);
    write(.034, pair);
    NEAR(feed.cams[1].cal.origin[0], .034, 1e-8);
    NEAR(feed.cams[2].cal.origin[0], -.030, 1e-8);
    CHECK(feed.cams[0].cal.origin[0] == 0 && feed.cams[2].cal.fx == 270);
    unlink(feed.alignment.path.c_str());
    unlink(r.path.c_str());
    rmdir(dir.c_str());
}

void TestCameraEdge() {
    // the picture is whole to grow - soft past the tracked hand, and fades out over the rest (the
    // defaults, 5 and 6 mm, start the fade 1 mm inside the tracked surface: the look Daenon picked)
    handcamera::Params p;
    CHECK(p.soft > 0 && p.grow > 0);
    CHECK(handcamera::Reach(p) > p.grow);
    CHECK(handcamera::Command("trace off", p) && handcamera::Reach(p) == p.grow);
    CHECK(handcamera::Command("trace on", p) && handcamera::Trace(p));
    CHECK(!handcamera::Command("trace maybe", p));
    CHECK(p.tight && handcamera::Command("tight off", p));
    CHECK(!handcamera::Trace(p) && handcamera::Resolve(p));
    NEAR(handcamera::Core(p), .0015, 1e-7);
    CHECK(handcamera::Command("margin 12", p));
    NEAR(handcamera::Reach(p), .005 + p.soft, 1e-7);
    CHECK(!handcamera::Command("margin nan", p) && !handcamera::Command("tight maybe", p));
    CHECK(handcamera::Command("tight on", p));
    NEAR(handcamera::Grow(p), .005, 1e-7);
    CHECK(handcamera::Trace(p));
    p.key = false;
    CHECK(!handcamera::Trace(p) && handcamera::Reach(p) == p.grow);
    p.key = true;
    NEAR(handcamera::Core(p), p.grow - p.soft, 1e-7);
    CHECK(handcamera::Command("grow 16", p) && handcamera::Command("soft 0", p));   // no fade: the surface's own edge
    NEAR(handcamera::Core(p), 0.016, 1e-7);
    // a fade longer than the reach starts under the tracked surface, by 4 mm at most
    CHECK(handcamera::Command("grow 4", p) && handcamera::Command("soft 6", p));
    NEAR(handcamera::Core(p), -0.002, 1e-7);
    CHECK(handcamera::Command("soft 30", p));
    NEAR(handcamera::Core(p), -0.004, 1e-7);
}

void TestStyles() {
    CHECK(handstyle::Names() == "ghost|solid|quest|galaxy|cosmos|nebula|blackhole|celestial|milkyway|rainbow|neon|chrome|xray|anime|ninja");
    CHECK(handstyle::Find("quest") && !handstyle::Find("Quest") && !handstyle::Find(""));
    const double at[3] = {0.1, -0.2, -0.4}, palm[3] = {-0.3, 0.2, 1}, up[3] = {0.2, 1, -0.2};
    const handstyle::Style &ghost = *handstyle::Find("ghost"), &quest = *handstyle::Find("quest");
    float glow[3] = {};   // quest's thumb glow in the open hand, the fist and the pinch
    const char *poses[3] = {"open", "fist", "pinch"};
    for (int k = 0; k < 3; ++k)
        for (int right = 0; right < 2; ++right) {
            handcut::Hand h;
            CHECK(handskin::DemoPose(poses[k], right, at, palm, up, 0, h));
            const handstyle::Tips g = handstyle::TipsFor(ghost, h.p), q = handstyle::TipsFor(quest, h.p);
            for (int f = 0; f < 5; ++f) {
                CHECK(g.weight[f] == 1.0f);
                if (f > 1) CHECK(q.weight[f] == 0.0f);
                for (int i = 0; i < 3; ++i) CHECK(q.at[3 * f + i] == h.p[4 + 4 * f][i]);
            }
            CHECK(q.weight[0] == q.weight[1] && g.reach == 0.016f);
            glow[k] = q.weight[0];
        }
    NEAR(glow[0], 0, 1e-6);
    NEAR(glow[1], 0, 1e-6);
    CHECK(glow[2] > 0.9f);
    // a pinch closing: none apart, all of it shut; a hand that isn't numbers doesn't glow
    handcut::Hand h;
    CHECK(handskin::DemoPose("pinch", true, at, palm, up, 0, h));
    float apart[21][3];
    std::memcpy(apart, h.p, sizeof apart);
    for (int i = 0; i < 3; ++i) apart[4][i] = apart[8][i] + (i == 0 ? handstyle::kPinchOpen : 0);
    NEAR(handstyle::TipsFor(quest, apart).weight[0], 0, 1e-6);
    apart[4][0] = NAN;
    NEAR(handstyle::TipsFor(quest, apart).weight[0], 0, 1e-6);
}

// handcut::Hands: uses fh_hands_v3_t FH_HEAD_VALID Standing pose when provided, and slerps HeadAt() otherwise.
void TestHandCutHead() {
    handcut::Hands hands;
    hands.SetPrediction(false, 0);
    const int64_t ms = 1'000'000;

    // 1. Producer sets FH_HEAD_VALID with head translated to (1, 2, 3) and rotated +90 deg yaw (+Y).
    handcut::Mat staleHead{};
    staleHead.m[0][0] = staleHead.m[1][1] = staleHead.m[2][2] = 1;
    fh_hands_v3_t v3{};
    std::memcpy(v3.v1.magic, FH_HANDS_MAGIC, 8);
    v3.v1.version = 3;
    v3.v1.size = sizeof(v3);
    v3.v1.seq = 2;
    v3.v1.capture_ns = 100 * ms;
    v3.v1.publish_ns = 110 * ms;
    v3.v1.nhands = 1;
    v3.v1.hands[0].id = 7;
    v3.v1.hands[0].flags = FH_HAND_RIGHT | FH_HAND_STEREO;
    for (int j = 0; j < 21; ++j) v3.v1.hands[0].pts[j][2] = -0.4f;
    v3.src.head_flags = FH_HEAD_VALID;
    v3.src.head_space = FH_SPACE_STANDING;
    v3.src.head_ns = 100 * ms;
    v3.src.head_p[0] = 1.0f, v3.src.head_p[1] = 2.0f, v3.src.head_p[2] = 3.0f;
    const float s45 = float(std::sqrt(0.5));
    v3.src.head_q[1] = s45, v3.src.head_q[3] = s45;   // +90 deg yaw about +Y: (0,0,-0.4) -> (-0.4,0,0)
    CHECK(hands.Feed(&v3, sizeof(v3), nullptr, staleHead, 110 * ms));
    CHECK(hands.shown().size() == 1);
    NEAR(hands.shown()[0].p[0][0], 0.6, 1e-4);
    NEAR(hands.shown()[0].p[0][1], 2.0, 1e-4);
    NEAR(hands.shown()[0].p[0][2], 3.0, 1e-4);

    // 2. Without FH_HEAD_VALID, HeadAt() interpolates (lerp + slerp) between bracketing history poses.
    handcut::Hands h2;
    h2.SetPrediction(false, 0);
    handcut::Mat mA{}, mB{};
    mA.m[0][0] = mA.m[1][1] = mA.m[2][2] = 1;
    // +90 deg yaw about +Y: col0 = (0,0,-1), col1 = (0,1,0), col2 = (1,0,0)
    mB.m[0][2] = 1.0f, mB.m[1][1] = 1.0f, mB.m[2][0] = -1.0f;
    mB.m[0][3] = 2.0f;
    fh_hands_v2_t v2{};
    std::memcpy(v2.v1.magic, FH_HANDS_MAGIC, 8);
    v2.v1.version = 2;
    v2.v1.size = sizeof(v2);
    v2.v1.seq = 2;
    v2.v1.capture_ns = 100 * ms;
    v2.v1.publish_ns = 100 * ms;
    v2.v1.nhands = 1;
    v2.v1.hands[0].id = 3;
    v2.v1.hands[0].flags = FH_HAND_RIGHT | FH_HAND_STEREO;
    for (int j = 0; j < 21; ++j) v2.v1.hands[0].pts[j][2] = -0.4f;
    CHECK(h2.Feed(&v2, sizeof(v2), nullptr, mA, 100 * ms));
    v2.v1.seq = 4;
    v2.v1.capture_ns = 110 * ms;   // midpoint between 100 ms (mA) and 120 ms (mB): +45 deg yaw, x = 1.0
    v2.v1.publish_ns = 120 * ms;
    CHECK(h2.Feed(&v2, sizeof(v2), nullptr, mB, 120 * ms));
    CHECK(h2.shown().size() == 1);
    NEAR(h2.shown()[0].p[0][0], 1.0 - 0.4 * std::sqrt(0.5), 1e-4);
    NEAR(h2.shown()[0].p[0][1], 0.0, 1e-4);
    NEAR(h2.shown()[0].p[0][2], -0.4 * std::sqrt(0.5), 1e-4);
}

// The glove looks: each style's glove is handgloves' name for it; the hand's frame is square, along
// the hand and out of its back (away from where the palm faces), for either hand; a fist charges, an
// open hand doesn't.
void TestGloves() {
    int gloves = 0;
    for (const handstyle::Style &st : handstyle::kStyles) {
        CHECK(st.glove == handgloves::Find(st.name));
        gloves += st.glove >= 0;
    }
    CHECK(gloves == handgloves::kCount);
    const double at[3] = {0.1, -0.2, -0.4}, palm[3] = {-0.3, 0.2, 1}, up[3] = {0.2, 1, -0.2};
    const double pn = std::sqrt(0.09 + 0.04 + 1);
    for (int right = 0; right < 2; ++right) {
        handcut::Hand h;
        CHECK(handskin::DemoPose("open", right, at, palm, up, 0, h));
        const handgloves::Frame f = handgloves::FrameOf(h.p, right);
        CHECK(f.ok);
        auto dot = [](const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
        NEAR(dot(f.along, f.along), 1, 1e-5);
        NEAR(dot(f.across, f.across), 1, 1e-5);
        NEAR(dot(f.back, f.back), 1, 1e-5);
        NEAR(dot(f.along, f.across), 0, 1e-5);
        NEAR(dot(f.along, f.back), 0, 1e-5);
        NEAR(dot(f.across, f.back), 0, 1e-5);
        float toIndex[3], toMiddle[3];
        for (int i = 0; i < 3; ++i) toIndex[i] = h.p[5][i] - h.p[17][i], toMiddle[i] = h.p[9][i] - h.p[0][i];
        CHECK(dot(f.across, toIndex) > 0 && dot(f.along, toMiddle) > 0);
        double facing = 0;
        for (int i = 0; i < 3; ++i) facing += f.back[i] * palm[i] / pn;
        CHECK(facing < -0.7);   // the back faces away from where the palm does
        CHECK(handgloves::Charge(h.p) < 0.2f);
        CHECK(handskin::DemoPose("fist", right, at, palm, up, 0, h));
        CHECK(handgloves::Charge(h.p) > 0.8f);
    }
    float flat[21][3] = {};
    CHECK(!handgloves::FrameOf(flat, true).ok && handgloves::Charge(flat) == 0);
}

int main() {
    TestStyles();
    TestGloves();
    TestCamera();
    TestCameraFit();
    TestCameraArm();
    TestCameraRows();
    TestRegistration();
    TestLensHandoff();
    TestLensFitReset();
    TestCameraColour();
    TestCameraEdge();
    TestRoomView();
    TestHold();
    TestHoldMoving();
    TestHoldFingers();
    TestFlow();
    TestHandCutHead();
    TestTiming();
    TestReady();
    TestGlide();
    TestRobot();
    TestMesh();
    TestRoomProjection();
    TestModels();
    for (int model = 0; model < handasset::kModels; ++model) {
        const int before = g_fail;
        TestSkin(model);
        if (g_fail > before) std::printf("  (model %s)\n", handasset::kModel[model].name);
    }
    // the slimmer-fingered models are thickened more than Godot's, the fullest (finger widths over
    // their knuckles' spacing, measured 2026-12-06: godot 0.87, asset 0.78, mrtk2 0.71)
    for (const char *slim : {"asset", "mrtk2", "babylon"})
        for (bool right : {false, true})
            CHECK(handskin::Fullness(handmodels::Find(slim), right) > handskin::Fullness(handmodels::Find("godot"), right) + 0.05);
    TestOwnModels();
    std::printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
