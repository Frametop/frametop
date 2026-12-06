// Unit tests for the hand controllers' pose and skeleton (pointer/driver/hands/skeleton.h): a
// made-up right and left hand, turned into SteamVR's bones and walked back up the bone tree.
// Build and run: just test-c (or g++ -std=c++17 -I. pointer/tests/handskeleton-test.cpp).
#include "pointer/driver/hands/skeleton.h"

#include <cstdio>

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

double Dist(Vec3 a, Vec3 b) { return md::Length(a - b); }

// A flat hand, palm down, fingers straight ahead (-Z), in the head frame: 40 cm ahead and 25 cm
// down. Joint frames as ft-hands fits them: -Z along the bone, +Y the back of the hand (up).
HandJoints FlatHand(bool right) {
    HandJoints h;
    h.right = right;
    const double side = right ? 1 : -1;   // the thumb is on the inside: -x for a right hand
    const Vec3 wrist{0.15 * side, -0.25, -0.30};
    const Quat ahead{};   // -Z ahead, +Y up: the identity
    h.joint[0] = {wrist, ahead};
    const double xs[4] = {-0.025, -0.005, 0.015, 0.033};   // index .. little, toward the little side
    for (int f = 0; f < 4; ++f)
        for (int i = 0; i < 4; ++i)
            h.joint[5 + 4 * f + i] = {wrist + Vec3{xs[f] * side, 0, -0.09 - 0.03 * i}, ahead};
    for (int i = 0; i < 4; ++i)
        h.joint[1 + i] = {wrist + Vec3{(-0.03 - 0.015 * i) * side, -0.01, -0.03 - 0.03 * i}, ahead};
    return h;
}

// Walks the parent-space bones back to model space (the raw pose's frame).
void ModelSpace(const HandController &c, Pose m[kBones]) {
    for (int b = 0; b < kBones; ++b) m[b] = skel::kParent[b] < 0 ? c.bones[b] : m[skel::kParent[b]] * c.bones[b];
}

void Check(bool right) {
    const HandJoints h = FlatHand(right);
    const Pose head{{0.1, 1.6, 0.2}, AxisAngle({0, 1, 0}, 30)};
    const HandController c = ToController(h, head);
    const char *name = right ? "right" : "left";

    // The aim runs from the wrist through the index and middle knuckles, with the thumb's side up.
    const Vec3 knuckles = (h.joint[5].p + h.joint[9].p) * 0.5;
    const Vec3 fingers = Rotate(head.q, md::Normalize(knuckles - h.joint[0].p));
    const Vec3 thumbSide = Rotate(head.q, {right ? -1.0 : 1.0, 0, 0});
    CHECK(md::Dot(Rotate(c.aim.q, {0, 0, -1}), fingers) > 0.999999, "%s: the aim follows the fingers", name);
    CHECK(md::Dot(Rotate(c.aim.q, {0, 1, 0}), thumbSide) > 0.98, "%s: the thumb's side is up", name);
    CHECK(Dist(c.aim.p, Apply(head, knuckles)) < 1e-9, "%s: at the knuckles", name);
    // The raw pose is the aim with the Frame model's tip offset taken off.
    const Pose tip = c.raw * TipOffset(right);
    CHECK(Dist(tip.p, c.aim.p) < 1e-9, "%s: raw * tip = aim", name);

    // Walked back up the tree, each bone sits on its joint.
    Pose m[kBones];
    ModelSpace(c, m);
    const int boneOf[21] = {1, 2, 3, 4, 5, 7, 8, 9, 10, 12, 13, 14, 15, 17, 18, 19, 20, 22, 23, 24, 25};
    double worst = 0;
    for (int j = 0; j < 21; ++j) worst = std::fmax(worst, Dist(Apply(c.raw, m[boneOf[j]].p), Apply(head, h.joint[j].p)));
    CHECK(worst < 1e-9, "%s: bones on their joints (worst %.3g m)", name, worst);
    for (int a = 0; a < 5; ++a) CHECK(Dist(m[26 + a].p, m[skel::kAuxOf[a]].p) < 1e-9, "%s: aux %d", name, a);

    // OpenVR's bone frames: a right hand's finger bones run along -X, a left hand's along +X.
    const Vec3 along = Rotate(m[8].q, {right ? -1.0 : 1.0, 0, 0});
    const Vec3 bone = md::Normalize(m[9].p - m[8].p);
    CHECK(md::Dot(along, bone) > 0.999, "%s: the index's middle bone runs along %sX (%.3f)", name, right ? "-" : "+",
          md::Dot(along, bone));
    // The metacarpal is between the wrist and the knuckle, aimed at the knuckle.
    const Vec3 meta = Rotate(m[6].q, {right ? -1.0 : 1.0, 0, 0});
    CHECK(md::Dot(meta, md::Normalize(m[7].p - m[6].p)) > 0.999, "%s: the metacarpal aims at the knuckle", name);
    // The wrist turns back to OpenXR's frame with Monado's turn.
    const Quat xr = m[1].q * skel::WristTurn(right);
    const Quat want = Conj(c.raw.q) * head.q * h.joint[0].q;
    const double dot = std::fabs(xr.w * want.w + xr.x * want.x + xr.y * want.y + xr.z * want.z);
    CHECK(dot > 0.9999, "%s: the wrist's frame (%.5f)", name, dot);
}

}  // namespace

int main() {
    Check(true);
    Check(false);
    if (failures) {
        std::printf("%d failure(s)\n", failures);
        return 1;
    }
    std::printf("handskeleton-test: all passed\n");
    return 0;
}
