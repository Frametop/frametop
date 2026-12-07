// Unit tests for the hand controllers' pose and skeleton (pointer/driver/hands/skeleton.h): a
// made-up right and left hand, turned into SteamVR's bones and walked back up the bone tree; the
// held pose with its trim (heldpose.h) and the palm turned up (palmup.h).
// Build and run: just test-c (or g++ -std=c++17 -I. pointer/tests/handskeleton-test.cpp).
#include "pointer/driver/hands/heldpose.h"
#include "pointer/driver/hands/palmup.h"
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

// Held as a game's controller: the aim points where the hand's frame does, its grip pose at the
// frame's origin, and the trim turns it up, inward (mirrored on the left) and rolls it.
void CheckHeld(bool right) {
    const char *name = right ? "right" : "left";
    const Pose frame = HeldFrame(FlatHand(right));
    const Vec3 fwd = Rotate(frame.q, {0, 0, -1});
    CHECK(md::Dot(fwd, md::Normalize(FlatHand(right).joint[9].p - FlatHand(right).joint[0].p)) > 0.999999,
          "%s: the frame points from the wrist through the middle knuckle", name);
    Pose aim = HeldAim(frame, {}, right);
    CHECK(md::Dot(Rotate(aim.q, {0, 0, -1}), fwd) > 0.999999, "%s: untrimmed, the aim points where the fist does", name);
    const Pose raw = aim * Inverse(TipOffset(right));
    CHECK(Dist((raw * GripOffset()).p, frame.p) < 1e-9, "%s: the grip pose at the frame's origin", name);
    CHECK(Dist(frame.p, FlatHand(right).joint[9].p) < 1e-9, "%s: the frame at the middle finger's first knuckle", name);
    // the move, along the frame: forward, toward the other hand, toward the thumb
    auto grip = [&](const PoseTrim &t) { return Rotate(Conj(frame.q), ((HeldAim(frame, t, right) * Inverse(TipOffset(right))) * GripOffset()).p - frame.p); };
    PoseTrim moved;
    moved.forward = 30, moved.inward = 10, moved.up = -20;
    const Vec3 g = grip(moved);
    CHECK(std::fabs(g.z + 0.030) < 1e-9 && std::fabs(g.x * (right ? -1 : 1) - 0.010) < 1e-9 && std::fabs(g.y + 0.020) < 1e-9,
          "%s: forward 30, inward 10, up -20 mm moves the grip so (%.4f %.4f %.4f)", name, g.x, g.y, g.z);
    // the trim, in the frame's own axes (+X the hand's right, +Y the thumb's side)
    auto local = [&](const PoseTrim &t, Vec3 v) { return Rotate(Conj(frame.q) * HeldAim(frame, t, right).q, v); };
    const double s20 = std::sin(20 * M_PI / 180);
    CHECK(std::fabs(local({20, 0, 0}, {0, 0, -1}).y - s20) < 1e-9, "%s: tilt 20 points 20 deg up", name);
    const double in = local({0, 20, 0}, {0, 0, -1}).x * (right ? -1 : 1);   // toward the other hand
    CHECK(std::fabs(in - s20) < 1e-9, "%s: turn 20 turns 20 deg inward (%.4f)", name, in);
    const Vec3 rolled = local({0, 0, 20}, {0, 1, 0});
    CHECK(md::Dot(local({0, 0, 20}, {0, 0, -1}), {0, 0, -1}) > 0.999999 && std::fabs(rolled.x * (right ? 1 : -1) - s20) < 1e-9,
          "%s: roll 20 keeps the aim and turns the top 20 deg outward", name);
}

// The flat hand is palm down: not up. Turned over (about the forearm) it faces the eyes.
void CheckPalmUp(bool right) {
    const char *name = right ? "right" : "left";
    HandJoints h = FlatHand(right);
    CHECK(!PalmUp(h, false), "%s: palm down isn't up", name);
    const Vec3 w = h.joint[0].p;
    for (Pose &j : h.joint) {
        const Vec3 d = j.p - w;
        j.p = Vec3{-d.x, -d.y - 0.30, w.z + d.z};   // at chest height: 30 cm under the eyes, ahead
    }
    CHECK(PalmUp(h, false), "%s: turned over at chest height, it's up", name);
    for (Pose &j : h.joint) j.p.z = -j.p.z;   // behind the head
    CHECK(!PalmUp(h, true), "%s: not where the head looks", name);
}

}  // namespace

// skel::Aimed with `up` along the aim (council 2026-12-06: -Z snapped 53 degrees off the ray): -Z still on
// the ray, and the frame still a turn (no zero axis).
static void CheckAimedDegenerate() {
    for (const Vec3 dir : {Vec3{0, 0, -1}, Vec3{0, -1, 0}, Vec3{0.6, 0, -0.8}}) {
        for (const double s : {1.0, -1.0}) {
            const Quat q = skel::Aimed({0, 0, 0}, dir, dir * s);
            const Vec3 fwd = Rotate(q, {0, 0, -1}), up = Rotate(q, {0, 1, 0});
            CHECK(md::Dot(fwd, dir) > 0.9999, "Aimed along (%g %g %g), up along it: -Z off the ray", dir.x, dir.y, dir.z);
            CHECK(std::fabs(md::Dot(up, dir)) < 1e-6 && md::Dot(up, up) > 0.999, "Aimed: no +Y square to the ray");
        }
    }
}

int main() {
    CheckAimedDegenerate();
    Check(true);
    Check(false);
    for (bool right : {true, false}) CheckHeld(right), CheckPalmUp(right);
    if (failures) {
        std::printf("%d failure(s)\n", failures);
        return 1;
    }
    std::printf("handskeleton-test: all passed\n");
    return 0;
}
