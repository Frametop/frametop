// Offline unit tests for hands/pcvr/fht_wire.h: wire layout, 21->26 joint mapping,
// FH_HEAD_VALID room-space transform, gesture/pinch flags, beacon parsing, gating, and loopback UDP.
#include "fht_wire.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cmath>
#include <cstdio>
#include <cstring>

static int failures = 0;
#define CHECK(c, ...)                                                                                   \
    do {                                                                                                \
        if (!(c)) {                                                                                     \
            std::printf("FAIL %s:%d: ", __FILE__, __LINE__);                                            \
            std::printf(__VA_ARGS__);                                                                   \
            std::printf("\n");                                                                          \
            ++failures;                                                                                 \
        }                                                                                               \
    } while (0)

static bool Near(double a, double b, double eps = 1e-4) { return std::fabs(a - b) <= eps; }

static fh_hands_v3_t MakeRightHand() {
    fh_hands_v3_t h{};
    std::memcpy(h.v1.magic, FH_HANDS_MAGIC, 8);
    h.v1.version = 3;
    h.v1.size = sizeof(fh_hands_v3_t);
    h.v1.capture_ns = 123456789ull;
    h.v1.nhands = 1;
    h.v1.hands[0].id = 7;
    h.v1.hands[0].flags = FH_HAND_RIGHT;
    h.v1.hands[0].confidence = 0.92f;

    h.fits[0].id = 7;
    h.fits[0].flags = FH_FIT_VALID;
    auto set_j = [&](int idx, float x, float y, float z, float r = 0.009f) {
        h.fits[0].joints[idx].p[0] = x;
        h.fits[0].joints[idx].p[1] = y;
        h.fits[0].joints[idx].p[2] = z;
        h.fits[0].joints[idx].q[0] = 0.f;
        h.fits[0].joints[idx].q[1] = 0.f;
        h.fits[0].joints[idx].q[2] = 0.f;
        h.fits[0].joints[idx].q[3] = 1.f;
        h.fits[0].joints[idx].radius = r;
    };
    set_j(0, 0.20f, -0.10f, -0.40f, 0.025f);  // wrist
    // Thumb (1..4)
    set_j(1, 0.17f, -0.10f, -0.42f);
    set_j(2, 0.16f, -0.10f, -0.45f);
    set_j(3, 0.16f, -0.10f, -0.48f);
    set_j(4, 0.18f, -0.10f, -0.50f);  // thumb tip
    // Index (5..8)
    set_j(5, 0.18f, -0.10f, -0.48f);
    set_j(6, 0.18f, -0.10f, -0.51f);
    set_j(7, 0.18f, -0.10f, -0.53f);
    set_j(8, 0.18f, -0.10f, -0.55f);
    // Middle (9..12)
    set_j(9, 0.20f, -0.10f, -0.48f);
    set_j(10, 0.20f, -0.10f, -0.52f);
    set_j(11, 0.20f, -0.10f, -0.55f);
    set_j(12, 0.20f, -0.10f, -0.58f);
    // Ring (13..16): tip right at thumb tip (ring pinch)
    set_j(13, 0.22f, -0.10f, -0.48f);
    set_j(14, 0.22f, -0.10f, -0.51f);
    set_j(15, 0.22f, -0.10f, -0.53f);
    set_j(16, 0.185f, -0.10f, -0.505f);
    // Little (17..20)
    set_j(17, 0.24f, -0.10f, -0.47f);
    set_j(18, 0.24f, -0.10f, -0.50f);
    set_j(19, 0.24f, -0.10f, -0.52f);
    set_j(20, 0.24f, -0.10f, -0.54f);
    return h;
}

static void TestGate() {
    CHECK(!ftpcvr::ShouldStream(false, true, true), "disabled never streams");
    CHECK(!ftpcvr::ShouldStream(true, false, true), "desktop/standalone does not stream to PC");
    CHECK(!ftpcvr::ShouldStream(true, true, false), "no PC discovered yet");
    CHECK(ftpcvr::ShouldStream(true, true, true), "enabled + Steam Link + PC streams");
}

static void TestBeacons() {
    ftpcvr::wire::Hello hello{ftpcvr::wire::kHelloMagic, 1, sizeof(ftpcvr::wire::Hello)};
    const auto b1 = ftpcvr::ParseBeacon(&hello, sizeof hello);
    CHECK(b1.recognized && !b1.is_head_pose && b1.pc_controllers == 0, "FHTP hello recognized");

    ftpcvr::wire::HeadPose hp{};
    hp.magic = ftpcvr::wire::kHeadMagic;
    hp.version = 2;
    hp.size = sizeof(ftpcvr::wire::HeadPose);
    hp.pc_controllers = 0b10;  // right controller present on PC
    const auto b2 = ftpcvr::ParseBeacon(&hp, sizeof hp);
    CHECK(b2.recognized && b2.is_head_pose && b2.pc_controllers == 0b10, "FHTH head pose parsed");

    const auto b3 = ftpcvr::ParseBeacon(&hp, 12);
    CHECK(!b3.recognized, "truncated FHTH rejected");
    uint64_t junk = 0x1122334455667788ull;
    CHECK(!ftpcvr::ParseBeacon(&junk, sizeof junk).recognized, "unknown magic rejected");
}

static void TestConversionAndRoomSpace() {
    fh_hands_v3_t h = MakeRightHand();
    // Embed Standing capture-time head pose: translated (+1, +1.5, +2), rotated 90 deg around +Y.
    h.src.head_flags = FH_HEAD_VALID;
    h.src.head_space = FH_SPACE_STANDING;
    h.src.head_p[0] = 1.0f;
    h.src.head_p[1] = 1.5f;
    h.src.head_p[2] = 2.0f;
    const fthand::Quat q90 = fthand::AxisAngle({0, 1, 0}, 90.0);
    h.src.head_q[0] = float(q90.x);
    h.src.head_q[1] = float(q90.y);
    h.src.head_q[2] = float(q90.z);
    h.src.head_q[3] = float(q90.w);

    fh_gestures_t g{};
    g.version = 3;
    g.pinch[1].flags = FH_PINCH_TRACKED | FH_PINCH_DOWN;
    g.pinch[1].strength = 0.95f;
    g.grip[1].flags = FH_PINCH_TRACKED;
    g.grip[1].strength = 0.15f;
    g.pinch2[1].flags = FH_PINCH_TRACKED;
    g.pinch2[1].strength = 0.25f;

    const auto p = ftpcvr::BuildPacket(h, sizeof h, &g, nullptr, false, 0b01, 0b10, 42, 999);
    CHECK(p.magic == ftpcvr::wire::kMagic && p.version == ftpcvr::wire::kVersion, "header magic/version");
    CHECK(p.size == sizeof(ftpcvr::wire::Packet) && p.sequence == 42, "header size/seq");
    CHECK((p.flags & ftpcvr::wire::kRoomSpace) && (p.flags & ftpcvr::wire::kPcStreaming), "packet flags");
    CHECK(p.timestamp_ns == 123456789, "capture timestamp preserved");

    CHECK(!p.hands[0].tracked && (p.hands[0].flags & ftpcvr::wire::kControllerHeld), "left untracked + held");
    CHECK(p.hands[1].tracked && p.hands[1].side == 1 && (p.hands[1].flags & ftpcvr::wire::kPcHasController),
          "right tracked + pc controller");
    CHECK((p.hands[1].buttons & ftpcvr::wire::kIndexPinch) != 0, "index pinch from gestures");
    CHECK((p.hands[1].buttons & ftpcvr::wire::kRingPinch) != 0, "ring pinch from joint distance");
    CHECK((p.hands[1].buttons & ftpcvr::wire::kGrip) == 0 && Near(p.hands[1].grip, 0.15), "grip strength");

    // Verify room-space placement of wrist (joint 1): head_p + R_y(90) * (0.20, -0.10, -0.40)
    // R_y(+90) * (x, y, z) = (z, y, -x) = (-0.40, -0.10, -0.20) -> (0.60, 1.40, 1.80).
    const auto &w = p.hands[1].joints[1].pose;
    CHECK(Near(w.px, 0.60) && Near(w.py, 1.40) && Near(w.pz, 1.80), "wrist in room (%.3f, %.3f, %.3f)", w.px, w.py, w.pz);

    // Verify palm (joint 0) is midpoint of wrist (0.20,-0.10,-0.40) and middle MCP (0.20,-0.10,-0.48) in head space
    // -> (0.20,-0.10,-0.44) -> R_y(90) -> (-0.44,-0.10,-0.20) + (1,1.5,2) = (0.56, 1.40, 1.80).
    const auto &palm = p.hands[1].joints[0].pose;
    CHECK(Near(palm.px, 0.56) && Near(palm.py, 1.40) && Near(palm.pz, 1.80), "palm in room");
}

// Who the poses go to: a found PC has a local address and keeps the stream while its beacons come;
// a named PC (HANDS_PCVR_HOST) is the only one whose beacons count.
static void TestDiscovery() {
    const auto ip = [](uint32_t a, uint32_t b, uint32_t c, uint32_t d) { return a << 24 | b << 16 | c << 8 | d; };
    CHECK(ftpcvr::LocalAddress(ip(10, 1, 2, 3)) && ftpcvr::LocalAddress(ip(192, 168, 1, 93)), "10/8 and 192.168/16 are local");
    CHECK(ftpcvr::LocalAddress(ip(172, 16, 0, 1)) && ftpcvr::LocalAddress(ip(172, 31, 255, 254)), "172.16/12 is local");
    CHECK(ftpcvr::LocalAddress(ip(169, 254, 7, 7)), "link-local is local");
    CHECK(!ftpcvr::LocalAddress(ip(172, 32, 0, 1)) && !ftpcvr::LocalAddress(ip(172, 15, 0, 1)), "172.15 and 172.32 aren't");
    CHECK(!ftpcvr::LocalAddress(ip(8, 8, 8, 8)) && !ftpcvr::LocalAddress(ip(127, 0, 0, 1)) && !ftpcvr::LocalAddress(ip(100, 64, 0, 1)),
          "public, loopback and CGNAT addresses aren't");

    const uint64_t s = 1'000'000'000ull;
    ftpcvr::BeaconInfo hello, head, junk;
    hello.recognized = true;
    head.recognized = head.is_head_pose = true, head.pc_controllers = 0b10;
    const uint32_t pc = ip(192, 168, 1, 50), other = ip(192, 168, 1, 66), far = ip(203, 0, 113, 9);

    ftpcvr::Discovery d;
    CHECK(d.Target(10 * s) == 0, "no PC before a beacon");
    CHECK(!d.Take(pc, 0, junk, 10 * s) && !d.Take(far, 0, hello, 10 * s) && d.Target(10 * s) == 0, "junk and a far address aren't taken");
    CHECK(d.Take(pc, 0, hello, 10 * s) && d.Target(10 * s) == pc && d.Controllers(10 * s) == 0, "a local PC's hello finds it");
    CHECK(d.Take(pc, 0, head, 11 * s) && d.Controllers(11 * s) == 0b10, "its head pose brings its controllers");
    CHECK(!d.Take(other, 0, head, 12 * s) && d.Target(12 * s) == pc, "another machine doesn't take the stream over");
    CHECK(d.Controllers(12 * s) == 0b10 && d.Controllers(13 * s) == 0, "the controllers go 2 s after the last head pose");
    CHECK(d.Target(15 * s) == pc && d.Target(16 * s) == 0, "the PC goes 5 s after its last beacon");
    CHECK(d.Take(other, 0, hello, 16 * s) && d.Target(16 * s) == other && d.Controllers(16 * s) == 0, "then another PC can be found");

    ftpcvr::Discovery n;   // HANDS_PCVR_HOST names `far`
    CHECK(!n.Take(pc, far, head, 20 * s) && n.Controllers(20 * s) == 0, "with a PC named, a local one's beacons don't count");
    CHECK(n.Take(far, far, head, 20 * s) && n.Controllers(20 * s) == 0b10, "the named PC's do, wherever it is");
}

static void TestLoopbackUdpRoundTrip() {
    const int rx = socket(AF_INET, SOCK_DGRAM, 0);
    const int tx = socket(AF_INET, SOCK_DGRAM, 0);
    CHECK(rx >= 0 && tx >= 0, "sockets created");
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;  // ephemeral port
    CHECK(bind(rx, reinterpret_cast<sockaddr *>(&addr), sizeof addr) == 0, "bind loopback");
    socklen_t alen = sizeof addr;
    CHECK(getsockname(rx, reinterpret_cast<sockaddr *>(&addr), &alen) == 0, "getsockname");

    const fh_hands_v3_t h = MakeRightHand();
    const auto sent = ftpcvr::BuildPacket(h, sizeof h, nullptr, nullptr, false, 0, 0, 7, 100);
    const ssize_t n_sent = sendto(tx, &sent, sizeof sent, 0, reinterpret_cast<sockaddr *>(&addr), sizeof addr);
    CHECK(n_sent == ssize_t(sizeof sent), "sendto packet");

    ftpcvr::wire::Packet got{};
    const ssize_t n_rx = recv(rx, &got, sizeof got, 0);
    CHECK(n_rx == ssize_t(sizeof got) && std::memcmp(&sent, &got, sizeof got) == 0, "exact packet round-trip");
    close(tx);
    close(rx);
}

int main() {
    TestGate();
    TestBeacons();
    TestDiscovery();
    TestConversionAndRoomSpace();
    TestLoopbackUdpRoundTrip();
    if (failures) return std::printf("pcvr-test: %d failures\n", failures), 1;
    std::printf("pcvr-test: ok\n");
    return 0;
}
