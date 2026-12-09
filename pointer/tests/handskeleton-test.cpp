// Unit tests for the hand controllers' pose and skeleton (pointer/driver/hands/skeleton.h): a
// made-up right and left hand, turned into SteamVR's bones and walked back up the bone tree; the
// held pose with its trim (heldpose.h), each game's own trims (gamepose.h) and the palm turned up
// (palmup.h).
// Build and run: just test-c (or g++ -std=c++17 -I. pointer/tests/handskeleton-test.cpp).
#include "pointer/driver/hands/gamepose.h"
#include "pointer/driver/hands/heldpose.h"
#include "pointer/driver/hands/palmup.h"
#include "pointer/driver/hands/skeleton.h"

#include <cstdio>
#include <fcntl.h>
#include <sys/stat.h>
#include <cstdlib>
#include <fstream>
#include <string>
#include <unistd.h>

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

// A game key's step (conf/ft_game_poses.py's NUDGES: the mirrored axes take the hand's sign) moves
// either hand the same way as the wearer sees it.
static void CheckGameKeyDirections() {
    const Pose frame{{0, 0, -0.4}, Quat{}};
    for (const bool right : {true, false}) {
        const char *name = right ? "right" : "left";
        const double m = right ? 1 : -1;   // "left" on a mirrored axis: inward on the right hand, outward on the left
        const Pose base = HeldAim(frame, PoseTrim{}, right);
        const Vec3 fwd0 = Rotate(base.q, {0, 0, -1}), top0 = Rotate(base.q, {0, 1, 0});
        auto aim = [&](PoseTrim t) { return HeldAim(frame, t, right); };
        PoseTrim t;
        t.tilt = 2;   // aim_up
        CHECK(Rotate(aim(t).q, {0, 0, -1}).y > fwd0.y + 0.03, "%s: aim_up doesn't aim up", name);
        t = {}, t.turn = 2 * m;   // aim_left
        CHECK(Rotate(aim(t).q, {0, 0, -1}).x < fwd0.x - 0.03, "%s: aim_left doesn't aim left", name);
        t = {}, t.roll = -2 * m;   // roll_left
        CHECK(Rotate(aim(t).q, {0, 1, 0}).x < top0.x - 0.03, "%s: roll_left doesn't roll the top left", name);
        t = {}, t.inward = 5 * m;   // move_left
        CHECK(std::fabs(aim(t).p.x - (base.p.x - 0.005)) < 1e-9, "%s: move_left isn't 5 mm left", name);
        t = {}, t.up = 5;   // move_up
        CHECK(std::fabs(aim(t).p.y - (base.p.y + 0.005)) < 1e-9, "%s: move_up isn't 5 mm up", name);
        t = {}, t.forward = 5;   // move_forward
        CHECK(std::fabs(aim(t).p.z - (base.p.z - 0.005)) < 1e-9, "%s: move_forward isn't 5 mm ahead", name);
    }
}

// The per-game file as conf/ft_game_poses.py writes it, and the helper's game-app file.
static void CheckGamePoseFile() {
    const std::string text =
        "# header\n"
        "steam.app.1 L 1 2 3 4 5 6 R -1 -2 -3 -4 -5 -6 One Game\n"
        "steam.app.2 L 1 2 3 4 5 x R 0 0 0 0 0 0\n"
        "steam.app.3 L 999 0 0 -999 0 0 R 0 0 0 0 0 0\n"
        "steam.app.1 L 7 0 0 0 0 0 R 0 0 0 0 0 0.5 Again\n";
    GamePose g = FindGamePose(text, "steam.app.1");
    CHECK(g.found && g.hand[0].tilt == 7 && g.hand[1].up == 0.5 && g.hand[0].turn == 0, "the last line for a game wins");
    CHECK(!FindGamePose(text, "steam.app.2").found, "a line with a bad number is skipped");
    g = FindGamePose(text, "steam.app.3");
    CHECK(g.found && g.hand[0].tilt == 180 && g.hand[0].forward == -200, "values held within range");
    CHECK(!FindGamePose(text, "steam.app").found && !FindGamePose(text, "").found, "a key matches whole");
    CHECK(GameAppKey("steam.app.5\tSome Game\n") == "steam.app.5", "game-app's key");
    CHECK(GameAppKey("") == "" && GameAppKey("has space\tx\n") == "", "no key from a bad game-app");
    // The same numbers and keys as conf/test/game-poses-test.py's Agree: both sides read a line alike.
    auto reads = [](const char *number) {
        return FindGamePose(std::string("k L ") + number + " 0 0 0 0 0 R 0 0 0 0 0 0\n", "k").found;
    };
    for (const char *ok : {"12", "-4", "+3", "2.5", ".5", "-.5", "2."}) CHECK(reads(ok), ok);
    for (const char *bad : {"0x10", "1_0", "1e3", "inf", "nan", ".", "-", "1,5", "--1"}) CHECK(!reads(bad), bad);
    CHECK(FindGamePose("k L -.5 0 0 0 0 0 R 0 0 0 0 0 0\n", "k").hand[0].tilt == -0.5, "-.5 reads as -0.5");
    CHECK(!reads(std::string(400, '9').c_str()), "400 nines are too big for a double");
    CHECK(reads(("1." + std::string(330, '5')).c_str()), "330 places still read");
    CHECK(reads(std::string(15, '9').c_str()) && !reads(std::string(16, '1').c_str()), "at most 15 whole digits");
    CHECK(std::fabs(FindGamePose("k L 1." + std::string(330, '5') + " 0 0 0 0 0 R 0 0 0 0 0 0\n", "k").hand[0].tilt - 1.5555555555555556) < 1e-12,
          "330 places read as their first 17");
    CHECK(!FindGamePose("x\rk L 1 0 0 0 0 0 R 0 0 0 0 0 0\n", "k").found, "a lone CR doesn't start a line");
    CHECK(FindGamePose("k L 1 0 0 0 0 0\rR 0 0 0 0 0 0\n", "k").found, "a CR inside a line is a space");
    CHECK(GameAppKey("#steam.app.1\tx\n") == "" && GameAppKey("a\vb\tx\n") == "" && GameAppKey("caf\xc3\xa9\tx\n") == "",
          "a key is printable ASCII and not a comment");
    CHECK(!FindGamePose("#g L 0 0 0 0 0 0 R 0 0 0 0 0 0\n", "#g").found, "a comment is never a game");

    char dir[] = "/tmp/gamepose-test.XXXXXX";
    if (!mkdtemp(dir)) {
        CHECK(false, "mkdtemp");
        return;
    }
    const std::string app = std::string(dir) + "/game-app", poses = std::string(dir) + "/poses.conf";
    std::ofstream(app) << "steam.app.1\tOne\n";
    std::ofstream(poses) << text;
    GamePoseWatch w;
    CHECK(w.Check(app, poses, true) && w.pose().found && w.pose().hand[0].tilt == 7, "the game's pose is read");
    CHECK(!w.Check(app, poses, true), "nothing changed: no change");
    CHECK(w.Check(app, poses, false) && !w.pose().found, "no game: none");
    CHECK(w.Check(app, poses, true), "the game again");
    std::ofstream(poses) << "steam.app.1 L 0 0 0 0 0 0 R 9 0 0 0 0 0\n";
    CHECK(w.Check(app, poses, true) && w.pose().hand[1].tilt == 9, "a rewritten file is read again");
    // A rename within one clock tick at the same size: only the inode tells.
    struct stat before;
    stat(poses.c_str(), &before);
    const std::string aside = poses + ".new";
    std::ofstream(aside) << "steam.app.1 L 0 0 0 0 0 0 R 8 0 0 0 0 0\n";
    const struct timespec same[2] = {before.st_atim, before.st_mtim};
    utimensat(AT_FDCWD, aside.c_str(), same, 0);
    std::rename(aside.c_str(), poses.c_str());
    CHECK(w.Check(app, poses, true) && w.pose().hand[1].tilt == 8, "a same-size rewrite in the same tick is read");
    std::remove(app.c_str()), std::remove(poses.c_str()), rmdir(dir);
}

int main() {
    CheckGameKeyDirections();
    CheckGamePoseFile();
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
