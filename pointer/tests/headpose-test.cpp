// Unit tests for hands/include/fh_headpose.h: FH_HEAD_VALID source-pose decoding and
// translation-lerp + quaternion-slerp interpolation across a pose history.
// Build and run: just test-c (or g++ -std=c++17 -I. pointer/tests/headpose-test.cpp).
#include "hands/include/fh_headpose.h"

#include <cmath>
#include <cstdio>
#include <limits>
#include <vector>

static int failures = 0;
#define CHECK(cond, what)                                              \
    do {                                                               \
        if (!(cond)) {                                                 \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, what); \
            ++failures;                                                \
        }                                                              \
    } while (0)
#define NEAR(a, b, tol, what) CHECK(std::fabs(double(a) - double(b)) <= (tol), what)

struct Mat34 {
    float m[3][4]{};
};

static Mat34 YawMat(double deg, double tx, double ty, double tz) {
    const double rad = deg * M_PI / 180.0;
    const double q[4] = {0.0, std::sin(rad * 0.5), 0.0, std::cos(rad * 0.5)};
    const double p[3] = {tx, ty, tz};
    Mat34 out{};
    fhhead::QuatToMat(q, p, out);
    return out;
}

static void Apply(const Mat34 &m, const double p[3], double out[3]) {
    for (int r = 0; r < 3; ++r) out[r] = m.m[r][0] * p[0] + m.m[r][1] * p[1] + m.m[r][2] * p[2] + m.m[r][3];
}

int main() {
    // 1. FromSrc: accepts valid Standing poses, rejects missing flags, non-Standing, zero/NaN inputs.
    {
        fh_hands_src_t src{};
        Mat34 m{};
        CHECK(!fhhead::FromSrc(src, m), "unset FH_HEAD_VALID rejected");

        src.head_flags = FH_HEAD_VALID;
        src.head_space = FH_SPACE_RAW;
        src.head_q[3] = 1.0f;
        CHECK(!fhhead::FromSrc(src, m), "non-Standing space rejected");

        src.head_space = FH_SPACE_STANDING;
        src.head_q[3] = 0.0f;
        CHECK(!fhhead::FromSrc(src, m), "zero quaternion rejected");

        src.head_q[1] = float(std::sqrt(0.5));
        src.head_q[3] = float(std::sqrt(0.5));
        src.head_p[0] = 1.0f, src.head_p[1] = 2.0f, src.head_p[2] = 3.0f;
        CHECK(fhhead::FromSrc(src, m), "valid Standing pose accepted");
        const double pt[3] = {0.0, 0.0, -0.5};
        double room[3]{};
        Apply(m, pt, room);
        NEAR(room[0], 0.5, 1e-5, "+90 yaw maps (0,0,-0.5) to (-0.5,0,0) + p.x");
        NEAR(room[1], 2.0, 1e-5, "p.y preserved");
        NEAR(room[2], 3.0, 1e-5, "p.z preserved");

        src.head_p[0] = std::numeric_limits<float>::quiet_NaN();
        CHECK(!fhhead::FromSrc(src, m), "NaN translation rejected");
    }

    // 2. Lerp: translation linear interpolation + shortest-arc quaternion slerp.
    {
        const Mat34 a = YawMat(0.0, 0.0, 0.0, 0.0);
        const Mat34 b = YawMat(90.0, 2.0, -1.0, 4.0);
        const Mat34 mid = fhhead::Lerp(a, b, 0.5);
        const double pt[3] = {0.0, 0.0, -1.0};
        double room[3]{};
        Apply(mid, pt, room);
        NEAR(room[0], 1.0 - std::sqrt(0.5), 1e-5, "45 deg slerp X");
        NEAR(room[1], -0.5, 1e-5, "mid Y");
        NEAR(room[2], 2.0 - std::sqrt(0.5), 1e-5, "45 deg slerp Z");

        // Crosses +/-180 deg via shortest arc (170 -> -170 is +20 deg, midpoint 180 deg).
        const Mat34 c = YawMat(170.0, 0.0, 0.0, 0.0);
        const Mat34 d = YawMat(-170.0, 0.0, 0.0, 0.0);
        const Mat34 wrap = fhhead::Lerp(c, d, 0.5);
        Apply(wrap, pt, room);
        NEAR(room[0], 0.0, 1e-5, "shortest-arc wrap X");
        NEAR(room[2], 1.0, 1e-5, "shortest-arc wrap Z (+1 at 180 deg)");
    }

    // 3. At: brackets timestamps, clamps ends, handles empty history.
    {
        struct Entry {
            int64_t ns;
            Mat34 m;
        };
        auto getNs = [](const Entry &e) { return e.ns; };
        auto getMat = [](const Entry &e) -> const Mat34 & { return e.m; };
        std::vector<Entry> hist;
        Mat34 out{};
        CHECK(!fhhead::At(hist, 100, getNs, getMat, out), "empty history returns false");

        hist.push_back({100, YawMat(0.0, 0.0, 0.0, 0.0)});
        hist.push_back({200, YawMat(90.0, 1.0, 0.0, 0.0)});
        hist.push_back({300, YawMat(90.0, 3.0, 0.0, 0.0)});

        CHECK(fhhead::At(hist, 50, getNs, getMat, out), "clamp before start");
        NEAR(out.m[0][3], 0.0, 1e-6, "clamped start X");

        CHECK(fhhead::At(hist, 150, getNs, getMat, out), "midpoint between 100 and 200");
        NEAR(out.m[0][3], 0.5, 1e-6, "interpolated X");

        CHECK(fhhead::At(hist, 250, getNs, getMat, out), "midpoint between 200 and 300");
        NEAR(out.m[0][3], 2.0, 1e-6, "interpolated X segment 2");

        CHECK(fhhead::At(hist, 400, getNs, getMat, out), "clamp past end");
        NEAR(out.m[0][3], 3.0, 1e-6, "clamped end X");
    }

    if (failures) return std::printf("%d failure(s)\n", failures), 1;
    std::printf("headpose-test: ok\n");
    return 0;
}
