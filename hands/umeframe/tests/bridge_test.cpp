// Unit tests for hands/umeframe/bridge.{h,cpp} and ume_geometry.{h,cpp}.
// Pure math + POSIX temp files (no ONNX Runtime or OpenVR required; runs in `just test-c` under ASAN).
#include "../backends/mediapipe/hand_fusion.h"
#include "../backends/umetrack/ume_geometry.h"
#include "../bridge.h"
#include "../output/controller_handover.h"
#include "../output/packet.h"
#include "../vr_games.h"

#include <sys/stat.h>
#include <unistd.h>

#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

namespace {

using namespace fht;
using namespace fht::bridge;

bool near(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) <= eps; }

// Builds a plausible open right or left hand in head frame (wrist at `wrist_pos`, fingers extending -Z).
HandState make_hand(Side side, Vec3 wrist_pos, int64_t t_ns, float finger_curl = 1.0f, float pinch_gap = 0.06f,
                    float mid_gap = 0.08f) {
    mediapipe::Hand3D h;
    h.right = (side == Side::Right);
    h.presence = 0.95f;
    h.cameras = 2;
    const float sx = h.right ? 1.0f : -1.0f;  // thumb on -X for right hand, +X for left hand
    auto& P = h.joints;
    P[0] = wrist_pos;
    // Knuckles (MCPs): index at -0.025*sx, middle 0, ring +0.02*sx, little +0.04*sx, 0.08m forward (-Z)
    P[5] = wrist_pos + Vec3{-0.025f * sx, 0.0f, -0.080f};
    P[9] = wrist_pos + Vec3{0.000f * sx, 0.0f, -0.085f};
    P[13] = wrist_pos + Vec3{0.022f * sx, 0.0f, -0.080f};
    P[17] = wrist_pos + Vec3{0.042f * sx, 0.0f, -0.072f};
    // Fingers along -Z scaled by finger_curl (1.0 = straight, 0.1 = curled back toward wrist)
    auto set_finger = [&](int mcp, float len) {
        Vec3 base = P[mcp];
        Vec3 dir = finger_curl >= 0.5f ? Vec3{0, 0, -1} : Vec3{0, -0.7f, 0.7f};
        dir = normalize(dir);
        P[mcp + 1] = base + dir * (len * 0.40f);
        P[mcp + 2] = base + dir * (len * 0.72f);
        P[mcp + 3] = base + dir * (len * 1.00f);
    };
    set_finger(5, 0.085f);
    set_finger(9, 0.095f);
    set_finger(13, 0.088f);
    set_finger(17, 0.070f);
    // Thumb chain placed relative to index tip (or middle tip if mid_gap < pinch_gap)
    P[1] = wrist_pos + Vec3{-0.025f * sx, -0.01f, -0.025f};
    P[2] = wrist_pos + Vec3{-0.042f * sx, -0.015f, -0.055f};
    if (mid_gap < pinch_gap) {
        P[4] = P[12] + Vec3{-mid_gap * sx, 0.0f, 0.0f};
        P[3] = lerp(P[2], P[4], 0.5f);
    } else {
        P[4] = P[8] + Vec3{-pinch_gap * sx, 0.0f, 0.0f};
        P[3] = lerp(P[2], P[4], 0.5f);
    }
    HandState s = mediapipe::to_openxr(h, t_ns);
    s.views = 2;
    s.sigma = 0.005f;
    return s;
}

void test_head_history() {
    UmeHeadHistory hist;
    Pose out{};
    assert(!hist.at(1'000'000'000LL, out));

    // Yaw 0 deg at t=1.0s -> Yaw 90 deg about +Y at t=2.0s
    Pose p0{{0, 1.5f, 0}, {1, 0, 0, 0}};
    const float h = 0.5f * 3.14159265f / 2.0f;
    // Negated quaternion (antipodal hemisphere) to verify shortest-path slerp!
    Pose p1{{1.0f, 1.5f, 0}, {-std::cos(h), 0, -std::sin(h), 0}};
    hist.add(1'000'000'000LL, p0);
    hist.add(2'000'000'000LL, p1);

    assert(hist.at(1'500'000'000LL, out));
    assert(near(out.position.x, 0.5f, 1e-3f));
    Vec3 fwd = rotate(out.orientation, {0, 0, -1});
    // 45 deg yaw about +Y rotates (0, 0, -1) to (-sin45, 0, -cos45)
    assert(near(fwd.x, -0.7071f, 2e-3f));
    assert(near(fwd.z, -0.7071f, 2e-3f));
    assert(!hist.at(500'000'000LL, out));   // too old
    assert(hist.at(2'030'000'000LL, out));  // within 100 ms forward clamp
}

void test_room_smoother_no_head_drag() {
    RoomHandSmoother sm("vr");
    // Hold hand completely fixed in room space while rotating head 90 degrees over 20 frames!
    const HandState hand_room = make_hand(Side::Right, {0.20f, 1.20f, -0.45f}, 0);
    for (int i = 0; i < 20; ++i) {
        const int64_t ts = 1'000'000'000LL + i * 33'333'333LL;
        const float yaw = static_cast<float>(i) * (3.14159265f / 2.0f) / 19.0f;
        const Pose head{{0.0f, 1.60f, 0.0f}, {std::cos(yaw * 0.5f), 0.0f, std::sin(yaw * 0.5f), 0.0f}};
        const Pose inv_h = inverse(head);

        // Convert static room hand into current head frame (as cameras observe it).
        HandState in_head = hand_room;
        in_head.timestamp_ns = ts;
        for (int j = 0; j < kJointCount; ++j) in_head.joints[j].pose = inv_h * hand_room.joints[j].pose;

        HandState out_head = sm.filter(1, in_head, head, true);
        // Convert back to room space: must stay pinned to hand_room with zero lag!
        Vec3 out_wrist_room = transform(head, out_head.pos(Joint::Wrist));
        Vec3 out_tip_room = transform(head, out_head.pos(Joint::IndexTip));
        assert(distance(out_wrist_room, hand_room.pos(Joint::Wrist)) < 0.001f);
        assert(distance(out_tip_room, hand_room.pos(Joint::IndexTip)) < 0.002f);
    }
}

void test_hand_publisher_v4() {
    fh_hands_v4_t mem{};
    UmeHandPublisher pub;
    pub.use(&mem);
    assert(std::memcmp(mem.v1.magic, FH_HANDS_MAGIC, 8) == 0);
    assert(mem.v1.version == FH_HANDS_VERSION);
    assert(mem.v1.size == sizeof(fh_hands_v4_t));
    assert(std::strcmp(mem.src.producer, "ft-hands-ume") == 0);

    const float yaw = 0.5f;
    const Pose head{{0.1f, 1.6f, -0.2f}, {std::cos(yaw * 0.5f), 0.0f, std::sin(yaw * 0.5f), 0.0f}};
    HandSnapshot s0{make_hand(Side::Right, {0.15f, -0.15f, -0.40f}, 1'000'000'000LL), 7, true};
    HandSnapshot s1{make_hand(Side::Right, {0.18f, -0.15f, -0.40f}, 1'033'333'333LL), 7, true};
    pub.write({s0}, 1'000'000'000ull, 1'005'000'000ull, head, true);
    pub.write({s1}, 1'033'333'333ull, 1'038'000'000ull, head, true);

    assert((mem.v1.seq & 1u) == 0);
    assert(mem.v1.nhands == 1);
    assert(mem.v1.ncapsules > 15);
    assert(mem.v1.hands[0].id == 7);
    assert((mem.v1.hands[0].flags & (FH_HAND_RIGHT | FH_HAND_STEREO)) == (FH_HAND_RIGHT | FH_HAND_STEREO));
    assert((mem.fits[0].flags & (FH_FIT_VALID | FH_FIT_RIGHT | FH_FIT_SETTLED | FH_FIT_ELBOW_HEAD_UP)) ==
           (FH_FIT_VALID | FH_FIT_RIGHT | FH_FIT_SETTLED | FH_FIT_ELBOW_HEAD_UP));
    // Verify quaternion ordering (x, y, z, w) in fh_hands_src_t and fh_joint_t!
    assert(near(mem.src.head_q[0], head.orientation.x));
    assert(near(mem.src.head_q[1], head.orientation.y));
    assert(near(mem.src.head_q[2], head.orientation.z));
    assert(near(mem.src.head_q[3], head.orientation.w));
    assert(mem.src.head_flags == FH_HEAD_VALID);
    assert(mem.src.head_space == FH_SPACE_STANDING);
    assert(mem.motion[0].flags == FH_MOTION_VALID);
    assert(mem.motion[0].views == 2);
    assert(mem.motion[0].vel[0] > 0.3f);   // moving +X at ~0.9 m/s
    assert(mem.fits[0].bone_len[4] > 0.05f);
    assert(mem.fits[0].elbow[2] > mem.fits[0].joints[0].p[2]);   // elbow behind wrist (+Z)
}

void test_gestures_and_publisher() {
    UmeGestureTracker g;
    fh_gestures_t mem{};
    UmeGesturePublisher gpub;
    // Simulate a previous tracker that left 3 begins and 2 ends (crashed mid-pinch!)
    std::memcpy(mem.magic, FH_GESTURES_MAGIC, 8);
    mem.version = FH_GESTURES_VERSION;
    mem.size = sizeof(fh_gestures_t);
    mem.pinch[1].begins = 3;
    mem.pinch[1].ends = 2;
    mem.pinch[1].flags = FH_PINCH_DOWN;
    gpub.use(&mem, g);
    assert(mem.pinch[1].ends == 3);
    assert((mem.pinch[1].flags & FH_PINCH_LOST) != 0);
    assert(std::strcmp(mem.producer, "ft-hands-ume") == 0);

    // Frame 1: open right hand
    int64_t t = 1'000'000'000LL;
    HandSnapshot open_r{make_hand(Side::Right, {0.15f, -0.10f, -0.40f}, t, 1.0f, 0.06f, 0.09f), 1, true};
    g.update(nullptr, &open_r, t);
    gpub.write(g, uint64_t(t), uint64_t(t));
    assert((mem.pinch[1].flags & FH_PINCH_TRACKED) != 0);
    assert((mem.pinch[1].flags & FH_PINCH_DOWN) == 0);

    // Frame 2: index pinch closes (5 mm)
    t += 33'000'000LL;
    HandSnapshot pinch_r{make_hand(Side::Right, {0.15f, -0.10f, -0.40f}, t, 1.0f, 0.005f, 0.09f), 1, true};
    g.update(nullptr, &pinch_r, t);
    gpub.write(g, uint64_t(t), uint64_t(t));
    assert((mem.pinch[1].flags & FH_PINCH_DOWN) != 0);
    assert(mem.pinch[1].begins == 4);
    assert(mem.pinch[1].ends == 3);

    // Frame 3: index pinch opens wide (50 mm)
    t += 33'000'000LL;
    HandSnapshot rel_r{make_hand(Side::Right, {0.15f, -0.10f, -0.40f}, t, 1.0f, 0.05f, 0.09f), 1, true};
    g.update(nullptr, &rel_r, t);
    gpub.write(g, uint64_t(t), uint64_t(t));
    assert((mem.pinch[1].flags & FH_PINCH_DOWN) == 0);
    assert(mem.pinch[1].ends == 4);

    // Test MGV32 hybrid gating: when gesture_model=true, geometric pinch alone stays off until PinchStart (6)
    t += 33'000'000LL;
    HandSnapshot hyb_r{make_hand(Side::Right, {0.15f, -0.10f, -0.40f}, t, 1.0f, 0.004f, 0.09f), 1, true};
    hyb_r.hand.gesture_model = true;
    hyb_r.hand.gesture = 0;
    g.update(nullptr, &hyb_r, t);
    assert((g.pinch(1).flags & FH_PINCH_DOWN) == 0);

    t += 33'000'000LL;
    hyb_r.hand.timestamp_ns = t;
    hyb_r.hand.gesture = 6;  // PinchStart
    g.update(nullptr, &hyb_r, t);
    assert((g.pinch(1).flags & FH_PINCH_DOWN) != 0);

    // Release on park/exit ends held pinch as lost
    t += 33'000'000LL;
    g.release(t);
    gpub.write(g, uint64_t(t), uint64_t(t));
    assert((mem.pinch[1].flags & FH_PINCH_DOWN) == 0);
    assert((mem.pinch[1].flags & FH_PINCH_LOST) != 0);
    assert(mem.pinch[1].begins == mem.pinch[1].ends);
}

void test_profile_and_model_resolution() {
    namespace fs = std::filesystem;
    const fs::path tmp = fs::temp_directory_path() / ("ft-ume-test-" + std::to_string(getpid()));
    fs::remove_all(tmp);
    fs::create_directories(tmp);

    // Profile round-trip
    const std::string ppath = (tmp / "state" / "ume-profile").string();
    UmeHandProfile in{1.07f, {0.95f, 1.02f, 1.0f, 0.98f, 1.05f}, true, true};
    assert(save_profile(ppath, in));
    UmeHandProfile out{};
    assert(load_profile(ppath, out));
    assert(out.valid && out.shape_applied && near(out.scale, 1.07f, 1e-4f));
    assert(near(out.digits[0], 0.95f, 1e-4f) && near(out.digits[4], 1.05f, 1e-4f));

    // Model resolution priority: missing -> split UmeTrack -> Meta DPE drop-in
    auto touch = [](const fs::path& p) {
        fs::create_directories(p.parent_path());
        std::ofstream(p) << "x";
    };
    const fs::path mroot = tmp / "models";
    assert(!resolve_ume_models(mroot.string()).ok);

    touch(mroot / "mediapipe" / "palm_detection_lite.onnx");
    touch(mroot / "mediapipe" / "hand_landmark_lite.onnx");
    touch(mroot / "umetrack" / "umetrack_hand_model.json");
    touch(mroot / "umetrack" / "umetrack_enc_int8.onnx");
    touch(mroot / "umetrack" / "umetrack_head_1view.onnx");
    touch(mroot / "umetrack" / "umetrack_head_2view.onnx");
    UmeModelLayout l1 = resolve_ume_models(mroot.string(), "auto");
    assert(l1.ok && l1.split && l1.model_mode == "int8");

    // Drop in Meta Quest 3 models -> auto-selected with zero code changes!
    touch(mroot / "umetrack" / "hand_model.json");
    touch(mroot / "umetrack" / "fwdpe_1view_int8.onnx");
    touch(mroot / "umetrack" / "fwdpe_2view_int8.onnx");
    UmeModelLayout l2 = resolve_ume_models(mroot.string(), "auto");
    assert(l2.ok && !l2.split && l2.model_mode == "meta_int8");

    // Explicit "int8" still picks split public UmeTrack
    UmeModelLayout l3 = resolve_ume_models(mroot.string(), "int8");
    assert(l3.ok && l3.split && l3.model_mode == "int8");

    fs::remove_all(tmp);
}

void test_ume_procrustes() {
    Vec3 src[7] = {{0, 0, 0}, {0.05f, 0, 0}, {0, 0.05f, 0}, {0, 0, 0.05f}, {-0.03f, 0.02f, 0.01f}, {0.02f, -0.04f, 0.03f}, {0.01f, 0.03f, -0.02f}};
    const float a = 0.7f;
    const Pose gt{{0.12f, -0.05f, -0.35f}, {std::cos(a * 0.5f), 0.2f * std::sin(a * 0.5f), 0.8f * std::sin(a * 0.5f), 0.565685f * std::sin(a * 0.5f)}};
    Vec3 dst[7];
    for (int i = 0; i < 7; ++i) dst[i] = transform(gt, src[i]);
    umetrack::Mat4 fit = umetrack::procrustes(src, dst, 7);
    for (int i = 0; i < 7; ++i) assert(distance(fit.apply(src[i]), dst[i]) < 1e-4f);
}

void test_vr_games_gating_and_wire() {
    using namespace fht::vrgames;
    const VrGamesDecision off{false, false, false, false};
    // Disabled -> always dormant regardless of scene or PC beacon
    assert(decide_gate(false, VrScene::None, false, true) == off);
    assert(decide_gate(false, VrScene::Game, false, true) == off);
    assert(decide_gate(false, VrScene::Link, false, true) == off);
    // Desktop / no scene app -> always dormant (no laser conflict with ft_pointer)
    assert(decide_gate(true, VrScene::None, false, true) == off);
    assert(decide_gate(true, VrScene::None, true, true) == off);
    // Standalone VR game -> local driver_fht active (even when dashboard briefly opens, avoiding role flap)
    const VrGamesDecision game_on{true, false, true, true};
    assert(decide_gate(true, VrScene::Game, false, false) == game_on);
    assert(decide_gate(true, VrScene::Game, true, true) == game_on);
    // Steam Link PCVR -> local driver_fht ALWAYS stays dormant (avoids vrlink fht_hand bug)
    assert(decide_gate(true, VrScene::Link, false, false) == (VrGamesDecision{false, false, false, true}));
    assert(decide_gate(true, VrScene::Link, false, true) == (VrGamesDecision{false, true, true, true}));
    assert(decide_gate(true, VrScene::Link, true, true) == (VrGamesDecision{false, true, false, true}));

    // Wire packet layout matches FHT1 v2 expected by driver_fht
    HandFrame lf{}, rf{};
    lf.hand = make_hand(Side::Left, {-0.15f, -0.1f, -0.4f}, 12345, 1.0f, 0.04f, 0.08f);
    rf.hand = make_hand(Side::Right, {0.15f, -0.1f, -0.4f}, 12345, 1.0f, 0.005f, 0.08f);
    rf.buttons = wire::kIndexPinch;
    rf.pinch[0] = 1.0f;
    wire::Packet pkt = make_packet(lf, rf, 42, 12345);
    assert(pkt.magic == wire::kMagic && pkt.version == wire::kVersion && pkt.size == sizeof(wire::Packet));
    assert(pkt.sequence == 42 && pkt.hands[0].tracked == 1 && pkt.hands[1].tracked == 1);
    assert((pkt.hands[1].buttons & wire::kIndexPinch) != 0);

    // HeldDetector yields side when physical controller sits in palm and releases once put down
    HeldDetector hd;
    auto t0 = HandoverClock::now();
    assert(hd.update(t0, true, {0.2f, 1.0f, -0.3f}, {0, 0, 0}, true, {0.22f, 1.0f, -0.3f}, {0, 0, 1}));
    assert(!hd.update(t0 + std::chrono::seconds(2), true, {0.2f, 1.0f, -0.3f}, {0, 0, 0}, false, {}, {0, 0, 1}));
}

}  // namespace

int main() {
    test_head_history();
    test_room_smoother_no_head_drag();
    test_hand_publisher_v4();
    test_gestures_and_publisher();
    test_profile_and_model_resolution();
    test_ume_procrustes();
    test_vr_games_gating_and_wire();
    std::printf("umeframe bridge_test: ok\n");
    return 0;
}
