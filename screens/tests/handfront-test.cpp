// Offline tests for handfront.h: a hand's square brought in front of the shared space's sheet, and held there steadily.
//
// Build and run: the justfile's test-c.
#include "../handfront.h"

#include <cstdio>

namespace {

int g_fail = 0, g_checks = 0;
void Check(bool ok, int line, const char *what) {
    ++g_checks;
    if (!ok) ++g_fail, std::printf("handfront-test.cpp:%d: FAILED: %s\n", line, what);
}
#define CHECK(cond) Check((cond), __LINE__, #cond)

using handfront::Bring;
using handfront::Plane;

const double kEyes[2][3] = {{-0.032, 1.5, 0}, {0.032, 1.5, 0}};

// A square `size` big round (x, y, z), facing the eyes.
handmesh::Quad Square(double x, double y, double z, double size) {
    handmesh::Mesh m;
    for (int i = 0; i < 8; ++i) {
        handmesh::Vertex v{};
        v.p[0] = float(x + (i & 1 ? 1 : -1) * size / 2), v.p[1] = float(y + (i & 2 ? 1 : -1) * size / 2), v.p[2] = float(z + (i & 4 ? 1 : -1) * size / 4);
        m.v.push_back(v);
    }
    handmesh::Quad q;
    CHECK(handmesh::Place(m, kEyes, 0.05, q));
    return q;
}

double Nearest(const handmesh::Quad &q, const Plane &s) {
    double least = 1e9;
    for (int c = 0; c < 4; ++c) {
        double p[3];
        for (int i = 0; i < 3; ++i) p[i] = q.pose.m[i][3] + ((c & 1 ? 1 : -1) * q.pose.m[i][0] + (c & 2 ? 1 : -1) * q.pose.m[i][1]) * q.size / 2;
        least = std::min(least, handfront::Before(s, p));
    }
    return least;
}

// Where an eye sees a point on a square: what's drawn there, -1..1 each way.
void Seen(const handmesh::Quad &q, const double eye[3], const double p[3], double out[2]) {
    float m[16];
    handmesh::EyeMatrix(q, eye, 0.05, 5, m);
    double c[4];
    for (int r = 0; r < 4; ++r) c[r] = m[r] * p[0] + m[4 + r] * p[1] + m[8 + r] * p[2] + m[12 + r];
    out[0] = c[0] / c[3], out[1] = c[1] / c[3];
}

void TestBring() {
    const Plane sheet{{0, 1.5f, -0.4f}, {0, 0, 1}};
    // in front of it already, or no sheet
    handmesh::Quad q = Square(0.1, 1.4, -0.3, 0.1);
    const handmesh::Quad was = q;
    CHECK(Bring(q, kEyes, {}) == 1 && Bring(q, kEyes, {sheet}) == 1 && q.size == was.size && q.nearer == 1);
    // past it, and off to the side
    for (const double x : {0.0, 0.3, -0.35}) {
        q = Square(x, 1.1, -0.6, 0.2);
        const handmesh::Quad far = q;
        CHECK(Nearest(q, sheet) < 0);
        const double k = Bring(q, kEyes, {sheet});
        CHECK(k < 1 && q.nearer == k && std::fabs(q.size - far.size * k - 0.064 * (1 - k)) < 1e-6 && std::fabs(q.distance - far.distance * k) < 1e-6);
        CHECK(Nearest(q, sheet) > handfront::kBefore - 1e-4);
        // it's seen the same way off: the square's middle, from between the eyes
        for (int i = 0; i < 3; ++i) CHECK(std::fabs((q.pose.m[i][3] - (i == 1 ? 1.5 : 0)) - k * (far.pose.m[i][3] - (i == 1 ? 1.5 : 0))) < 1e-5);
        // nothing of it is cut off: what either eye saw on it, it sees there
        for (const auto &eye : kEyes)
            for (int c = 0; c < 4; ++c) {
                double p[3], at[2];
                for (int i = 0; i < 3; ++i) p[i] = far.pose.m[i][3] + ((c & 1 ? 1 : -1) * far.pose.m[i][0] + (c & 2 ? 1 : -1) * far.pose.m[i][1]) * far.size / 2;
                Seen(q, eye, p, at);
                CHECK(std::fabs(at[0]) < 1.0001 && std::fabs(at[1]) < 1.0001);
            }
        // and a hand's point is drawn on it where the eye's line to it meets it
        const double p[3] = {x + 0.04, 1.13, -0.62};
        for (const auto &eye : kEyes) {
            double at[2];
            Seen(q, eye, p, at);
            CHECK(std::fabs(at[0]) < 1 && std::fabs(at[1]) < 1);
            double on[3], line[3], cross = 0;
            for (int i = 0; i < 3; ++i) on[i] = q.pose.m[i][3] + (at[0] * q.pose.m[i][0] - at[1] * q.pose.m[i][1]) * q.size / 2 - eye[i], line[i] = p[i] - eye[i];
            for (int i = 0; i < 3; ++i) cross += std::pow(on[i] * line[(i + 1) % 3] - on[(i + 1) % 3] * line[i], 2);
            CHECK(std::sqrt(cross) < 1e-4);
        }
    }
    // two: in front of both
    const Plane nearer{{0, 1.5f, -0.3f}, {0, 0, 1}};
    q = Square(0, 1.3, -0.6, 0.15);
    Bring(q, kEyes, {sheet, nearer});
    CHECK(Nearest(q, nearer) > handfront::kBefore - 1e-4);
    // one the eyes are past, or all but: as it was; and never too near to see
    q = Square(0, 1.3, -0.6, 0.15);
    CHECK(Bring(q, kEyes, {Plane{{0, 1.5f, 0.1f}, {0, 0, 1}}}) == 1 && Bring(q, kEyes, {Plane{{0, 1.5f, -0.02f}, {0, 0, 1}}}) == 1);
    Bring(q, kEyes, {Plane{{0, 1.5f, -0.05f}, {0, 0, 1}}});
    CHECK(std::fabs(q.distance - handfront::kNearest) < 1e-6);
}

// Held steady: nearer at once, back only after it's stayed unneeded a while, and slowly.
void TestSteady() {
    const Plane sheet{{0, 1.5f, -0.4f}, {0, 0, 1}};
    // Need and Apply are Bring in two
    handmesh::Quad a = Square(0.1, 1.1, -0.6, 0.2), b = a;
    const double need = handfront::Need(a, kEyes, {sheet});
    CHECK(need < 1 && handfront::Apply(a, kEyes, need) == Bring(b, kEyes, {sheet}) && a.size == b.size && a.distance == b.distance);
    CHECK(handfront::Need(Square(0.1, 1.4, -0.3, 0.1), kEyes, {sheet}) == 1);

    handfront::Steady st;
    const int64_t ms = 1000000;
    CHECK(st.Next(1, 0) == 1);
    CHECK(st.Next(0.6, 10 * ms) == 0.6);                // a plane comes: nearer at once
    CHECK(st.Next(1, 20 * ms) == 0.6);                  // it goes: held
    CHECK(st.Next(0.8, 30 * ms) == 0.6);                // a farther one: still held
    CHECK(st.Next(0.5, 40 * ms) == 0.5);                // a nearer one: at once again, and the wait starts over
    CHECK(st.Next(1, 40 * ms + st.kHoldNs - ms) == 0.5);
    const double back = st.Next(1, 40 * ms + st.kHoldNs + 10 * ms);
    CHECK(back > 0.5 && back < 0.51);                   // then back, slowly
    double k = back;
    for (int64_t t = 40 * ms + st.kHoldNs + 20 * ms; t < 40 * ms + st.kHoldNs + 2000 * ms; t += 10 * ms) {
        const double next = st.Next(1, t);
        CHECK(next >= k && next - k < 0.0051);
        k = next;
    }
    CHECK(k == 1);
    // easing back stops at what's needed
    st.Next(0.4, 5000 * ms);
    for (int64_t t = 5000 * ms; t < 8000 * ms; t += 10 * ms) st.Next(0.7, t);
    CHECK(st.k == 0.7);
    // a long gap doesn't jump it back
    st.Next(0.3, 9000 * ms);
    CHECK(st.Next(1, 60000 * ms) < 0.351);   // at most a tenth of a second's worth a step
}

}  // namespace

int main() {
    TestBring();
    TestSteady();
    std::printf("handfront-test: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
