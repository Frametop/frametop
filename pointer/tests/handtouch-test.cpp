// Unit tests for thumb and finger touches that meet on the avatar (pointer/driver/hands/touch.h): a
// made-up right and left hand pinching index to thumb, with a thumb a fifth longer than a typical hand's,
// so its turns alone leave the typical hand's thumb short of the index; and an open hand.
// Build and run: just test-c (or g++ -std=c++17 -I. pointer/tests/handtouch-test.cpp).
#include "pointer/driver/hands/touch.h"

#include <cstdio>
#include <cstring>
#include <initializer_list>

using namespace fthand;

static int failures = 0;
#define CHECK(cond, ...)                                       \
    do {                                                       \
        if (!(cond)) {                                         \
            std::printf("FAIL %s:%d: ", __FILE__, __LINE__);   \
            std::printf(__VA_ARGS__);                          \
            std::printf("\n");                                 \
            ++failures;                                        \
        }                                                      \
    } while (0)

namespace {

// A chain of joints from `at`, each bone `len` long, turned down (about the hand's x) by `downDeg`.
// -Z ahead, +Y the back of the hand. Each joint's frame aims along its bone.
void Finger(HandJoints &h, int first, Vec3 at, const double len[3], const double downDeg[3]) {
    h.joint[first].p = at;
    for (int i = 0; i < 3; ++i) {
        const double a = downDeg[i] * M_PI / 180;
        const Vec3 dir{0, -std::sin(a), -std::cos(a)};
        h.joint[first + i + 1].p = h.joint[first + i].p + dir * len[i];
    }
    for (int i = 0; i < 4; ++i) {   // the tip takes its bone's frame
        const int j = first + i, from = i < 3 ? j : j - 1;
        h.joint[j].q = skel::Aimed(h.joint[from].p, h.joint[from + 1].p, {0, 1, 0});
    }
}

// A hand palm down in the head frame, 40 cm ahead and 25 cm down. pinch: the index curls and the
// thumb tip rests 1 cm from the index tip; else the hand is open and the thumb out to the side.
// The thumb is a fifth longer than kTypicalThumb.
HandJoints Hand(bool right, bool pinch) {
    HandJoints h;
    h.right = right;
    const double side = right ? 1 : -1;   // the thumb is on the inside: -x for a right hand
    const Vec3 wrist{0.15 * side, -0.25, -0.30};
    h.joint[0] = {wrist, Quat{}};
    const double xs[4] = {-0.022, -0.003, 0.015, 0.031};   // index .. little, toward the little side
    const double knuckle[4] = {0.068, 0.066, 0.059, 0.054};
    const double lens[4][3] = {{0.040, 0.023, 0.018}, {0.045, 0.026, 0.019}, {0.041, 0.026, 0.019}, {0.033, 0.018, 0.017}};
    const double curled[3] = {40, 75, 95}, flat[3] = {0, 0, 0};
    for (int f = 0; f < 4; ++f)
        Finger(h, 5 + 4 * f, wrist + Vec3{xs[f] * side, 0, -knuckle[f]}, lens[f], pinch && f == 0 ? curled : flat);
    // the thumb: three bones of its own lengths in a gentle bend, laid back from the target so its
    // tip lands there
    const Vec3 target = pinch ? h.joint[8].p + Vec3{-0.010 * side, 0, 0} : wrist + Vec3{-0.13 * side, -0.02, -0.06};
    const Vec3 nominal = wrist + Vec3{-0.025 * side, -0.012, -0.025};
    const double scale = 1.2, lens3[3] = {0.046 * scale, 0.032 * scale, 0.024 * scale};
    const Vec3 along = md::Normalize(target - nominal), out = md::Normalize(md::Cross(along, {0, 1, 0})) * side;
    const double bend[3] = {-0.25, 0, 0.25};   // out, then in: each bone's direction
    Vec3 dir[3];
    Vec3 at = target;
    for (int i = 2; i >= 0; --i) dir[i] = md::Normalize(along + out * bend[i]), at = at - dir[i] * lens3[i];
    h.joint[1].p = at;
    for (int i = 0; i < 3; ++i) h.joint[2 + i].p = h.joint[1 + i].p + dir[i] * lens3[i];
    for (int j = 1; j <= 4; ++j) h.joint[j].q = skel::Aimed(h.joint[j < 4 ? j : 3].p, h.joint[j < 4 ? j + 1 : 4].p, {0, 1, 0});
    return h;
}

// The thumb tip to index tip gap on a typical hand given these bones' turns (what an avatar shows).
double TypicalGap(const HandController &c, int f) {
    const touch::Skel s = touch::Typical(c.bones);
    return md::Length(s.g[touch::kThumbTip].p - s.g[touch::FingerTip(f)].p);
}

void CheckPinch(bool right) {
    const char *name = right ? "right" : "left";
    const HandJoints h = Hand(right, true);
    const Pose head{{0.1, 1.6, 0.2}, AxisAngle({0, 1, 0}, 30)};
    const TouchSettings t;
    double w[4];
    TouchWeights(h, t, w);
    CHECK(w[0] > 0.999, "%s: the thumb on the index weighs 1 (%.3f)", name, w[0]);
    CHECK(w[3] == 0, "%s: the little finger, far off, weighs 0 (%.3f)", name, w[3]);

    HandController c = ToController(h, head);
    const HandController before = c;
    const double gap0 = TypicalGap(c, 0);
    MeetTouches(c, w, t);
    const double gap1 = TypicalGap(c, 0);
    std::printf("%s pinch: typical hand's thumb to index %.1f mm, then %.1f mm\n", name, gap0 * 1000, gap1 * 1000);
    CHECK(gap0 > 0.020, "%s: copied turns leave a gap on a typical hand (%.1f mm)", name, gap0 * 1000);
    CHECK(gap1 < (t.padMm + 4) / 1000, "%s: after, the tips meet about a pad apart (%.1f mm)", name, gap1 * 1000);

    // Only turns change: every bone keeps its offset (your lengths), the wrist and the untouched
    // fingers keep their turns, and the aux bones still copy their fingers.
    double moved = 0;
    for (int b = 0; b < 26; ++b) moved = std::fmax(moved, md::Length(c.bones[b].p - before.bones[b].p));
    CHECK(moved < 1e-12, "%s: no bone's offset moved (%.3g m; the aux bones follow their fingers)", name, moved);
    for (int b : {1, 11, 12, 13, 16, 21}) {
        const Quat &q = c.bones[b].q, &o = before.bones[b].q;
        CHECK(std::fabs(q.w * o.w + q.x * o.x + q.y * o.y + q.z * o.z) > 1 - 1e-12, "%s: bone %d keeps its turn", name, b);
    }
    Pose m[kBones];
    for (int b = 0; b < kBones; ++b) m[b] = skel::kParent[b] < 0 ? c.bones[b] : m[skel::kParent[b]] * c.bones[b];
    for (int a = 0; a < 5; ++a) CHECK(md::Length(m[26 + a].p - m[skel::kAuxOf[a]].p) < 1e-9, "%s: aux %d follows", name, a);

    // Off: nothing changes.
    HandController off = before;
    TouchSettings no = t;
    no.on = false;
    MeetTouches(off, w, no);
    CHECK(std::memcmp(&off.bones, &before.bones, sizeof off.bones) == 0, "%s: HANDS_TOUCH_MEET=0 leaves the bones", name);
}

void CheckOpen(bool right) {
    const char *name = right ? "right" : "left";
    const HandJoints h = Hand(right, false);
    double w[4];
    TouchWeights(h, TouchSettings{}, w);
    CHECK(w[0] == 0 && w[1] == 0 && w[2] == 0 && w[3] == 0, "%s: an open hand weighs 0 everywhere", name);
    HandController c = ToController(h, {{0, 1.6, 0}, Quat{}});
    const HandController before = c;
    MeetTouches(c, w, TouchSettings{});
    CHECK(std::memcmp(&c.bones, &before.bones, sizeof c.bones) == 0, "%s: an open hand is left as it was", name);
}

}  // namespace

int main() {
    for (bool right : {true, false}) CheckPinch(right), CheckOpen(right);
    if (failures) {
        std::printf("%d failure(s)\n", failures);
        return 1;
    }
    std::printf("handtouch-test: all passed\n");
    return 0;
}
