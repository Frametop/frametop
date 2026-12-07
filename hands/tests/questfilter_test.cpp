// QuestFilter (track/questfilter.h): a resting hand stays put, a finger that moves is followed by itself (the rest of
// the hand doesn't move with it), the wrist's turn and a right hand's mirror come through, and a gap starts over.
//   build/questfilter-test
#include "../track/questfilter.h"

#include <cmath>
#include <cstdio>

static int failures = 0;
#define CHECK(c, ...)                                                                \
    do {                                                                             \
        if (!(c)) std::printf("FAIL %s:%d: ", __FILE__, __LINE__), std::printf(__VA_ARGS__), std::printf("\n"), ++failures; \
    } while (0)

namespace {

using quest::Mat4;

Mat4 turned(double yaw, V3 at, bool mirrored) {
    Mat4 m;
    m.m[0][0] = std::cos(yaw), m.m[0][2] = std::sin(yaw), m.m[2][0] = -std::sin(yaw), m.m[2][2] = std::cos(yaw);
    for (int i = 0; i < 3; ++i) m.m[i][3] = at[i];
    return mirrored ? m * Mat4::scale(-1, 1, 1) : m;
}

double yaw_of(const Mat4 &m) {   // with the mirror taken out
    const double s = m.det3() < 0 ? -1 : 1;
    return std::atan2(m.m[0][2], m.m[0][0] * s);
}

}  // namespace

int main() {
    const double dt = 1.0 / 60;
    for (bool mirrored : {false, true}) {
        QuestFilter f;
        QuestFilter::Pose rest;
        rest.wrist = turned(0.2, {0.1, -0.2, 0.4}, mirrored);
        for (size_t j = 0; j < 20; ++j) rest.angles[j] = 0.3f;
        double t = 10;
        for (int i = 0; i < 30; ++i, t += dt) f.step(t, rest, nullptr);
        const QuestFilter::Pose &still = f.step(t, rest, nullptr);
        t += dt;
        CHECK(std::fabs(still.angles[5] - 0.3f) < 1e-6 && std::fabs(still.wrist.m[0][3] - 0.1) < 1e-9, "a resting hand moved");
        CHECK((still.wrist.det3() < 0) == mirrored, "the mirror was lost");

        // the index finger curls 1 rad at 6 rad/s; the rest stays
        QuestFilter::Pose curl = rest;
        double reached = -1;
        for (int i = 0; i < 30; ++i, t += dt) {
            const float a = float(0.3 + std::min(1.0, (i + 1) * dt * 6));
            for (size_t j = 4; j < 8; ++j) curl.angles[j] = a;
            const QuestFilter::Pose &o = f.step(t, curl, nullptr);
            CHECK(std::fabs(o.angles[13] - 0.3f) < 1e-6, "the ring finger moved with the index");
            CHECK(std::fabs(o.wrist.m[0][3] - 0.1) < 1e-9, "the wrist moved with the index");
            if (reached < 0 && o.angles[6] > 1.25f) reached = (i + 1) * dt;
        }
        // the input gets there at 0.167 s; the filtered finger within 50 ms of it
        CHECK(reached > 0 && reached < 1.0 / 6 + 0.05, "the curl got within 0.05 rad after %.3f s", reached);

        // the wrist turns 0.6 rad at 3 rad/s and moves 10 cm at 0.5 m/s
        double turn_at = -1, move_at = -1;
        QuestFilter::Pose go = curl;
        for (int i = 0; i < 40; ++i, t += dt) {
            const double u = std::min(1.0, (i + 1) * dt * 5);
            go.wrist = turned(0.2 + 0.6 * u, {0.1 + 0.1 * u, -0.2, 0.4}, mirrored);
            const QuestFilter::Pose &o = f.step(t, go, nullptr);
            CHECK((o.wrist.det3() < 0) == mirrored, "the mirror was lost turning");
            if (turn_at < 0 && std::fabs(yaw_of(o.wrist) - 0.8) < 0.03) turn_at = (i + 1) * dt;
            if (move_at < 0 && std::fabs(o.wrist.m[0][3] - 0.2) < 0.003) move_at = (i + 1) * dt;
        }
        CHECK(turn_at > 0 && turn_at < 0.2 + 0.08, "the turn got within 0.03 rad after %.3f s", turn_at);
        CHECK(move_at > 0 && move_at < 0.2 + 0.08, "the move got within 3 mm after %.3f s", move_at);
        CHECK(norm(f.velocity()) < 0.2, "a wrist that stopped still has %.2f m/s", norm(f.velocity()));

        // after a gap, the pose is taken as it is
        QuestFilter::Pose away = rest;
        away.wrist = turned(-1.0, {-0.3, 0, 0.3}, mirrored);
        const QuestFilter::Pose &o = f.step(t + 1.0, away, nullptr);
        CHECK(std::fabs(o.wrist.m[0][3] + 0.3) < 1e-9 && std::fabs(yaw_of(o.wrist) + 1.0) < 1e-6, "a gap didn't start over");
    }

    // a digit the model is unsure of (sigma twice sigma_ref) is smoothed harder than one it's sure of
    QuestFilterParams p;
    p.sigma_ref = 0.01;
    QuestFilter f(p);
    QuestFilter::Pose a;
    float sigma[21];
    for (float &s : sigma) s = 0.01f;
    for (int i : {1, 8, 9, 10}) sigma[i] = 0.02f;   // the index finger's landmarks
    f.step(0, a, sigma);
    QuestFilter::Pose b = a;
    for (size_t j = 4; j < 12; ++j) b.angles[j] = 1.0f;   // index and middle move alike
    const QuestFilter::Pose &o = f.step(dt, b, sigma);
    CHECK(o.angles[5] < o.angles[9], "the doubted index (%.3f) followed as fast as the middle (%.3f)", o.angles[5], o.angles[9]);

    if (failures) return std::printf("%d failures\n", failures), 1;
    std::printf("questfilter: ok\n");
    return 0;
}
