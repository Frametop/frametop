// ft-handspcvr: streams Frametop's tracked hands (fh_hands / fh_gestures) over UDP to a Windows
// or Linux PC running UmeFrame's driver_fht while Steam Link (vrlink.client) is active.
//
// Works with every Frametop hand-tracking engine (Frametop v30a, Quest 3 DPE, or public UmeTrack):
// reads /run/user/UID/frametop-hands/{hands,gestures} under their sequence lock, auto-discovers
// the PC via driver_fht's UDP 27871 beacons (or sends to HANDS_PCVR_HOST=<ip>), relays real
// Frame controller hold state via pointer/driver/hands/held.h, and stays completely idle outside
// Steam Link sessions.
//
// Who gets the poses (fht_wire.h, Discovery): a beacon is just a UDP packet, so anything on the
// network can send one. A PC found by its beacons has to have a private or link-local address,
// and while its beacons keep coming no other machine's take the stream over. With
// HANDS_PCVR_HOST=<ip> only that address is sent to, and only its beacons count.
//
// What it asks SteamVR: once a second, which app the scene is and which devices are the real
// controllers; the poses once per hands frame sent, and nothing while it isn't streaming.
//
// Config (~/.config/frametop.conf, reloaded every second):
//   HANDS_PCVR=0|1           (default 0; or pass --always to stream regardless of conf/scene)
//   HANDS_PCVR_HOST=auto|IP  (default auto: listen on UDP 27871 for driver_fht FHTP/FHTH beacons)
//   HANDS_PCVR_PORT=27870    (UDP port on the PC where driver_fht listens)
//   HANDS_PCVR_HEAD_PORT=27871 (local UDP port listening for PC beacons)
#include "fht_wire.h"

#include "../../conf/ft_conf.h"
#include "../../conf/vrdevices.h"
#include "../../pointer/driver/hands/held.h"
#include "../include/fh_shm.hpp"

#include <openvr.h>
#include "../../conf/vrscene.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

namespace {

std::atomic<bool> g_stop{false};
void OnSignal(int) { g_stop.store(true); }

uint64_t MonoNs() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return uint64_t(ts.tv_sec) * 1'000'000'000ull + uint64_t(ts.tv_nsec);
}

uint16_t ParsePort(const std::string &s, uint16_t def) {
    if (s.empty()) return def;
    char *end = nullptr;
    const long v = std::strtol(s.c_str(), &end, 10);
    return (end && *end == '\0' && v > 0 && v <= 65535) ? static_cast<uint16_t>(v) : def;
}

fthand::Pose PoseFromOpenVR(const vr::HmdMatrix34_t &m) {
    const md::Basis b{
        {m.m[0][0], m.m[1][0], m.m[2][0]},
        {m.m[0][1], m.m[1][1], m.m[2][1]},
        {m.m[0][2], m.m[1][2], m.m[2][2]},
    };
    return {{m.m[0][3], m.m[1][3], m.m[2][3]}, fthand::FromBasis(b)};
}

// An IPv4 address as text -> host byte order, or 0.
uint32_t ParseIpv4(const std::string &s) {
    in_addr a{};
    return inet_pton(AF_INET, s.c_str(), &a) == 1 ? ntohl(a.s_addr) : 0;
}

std::string FormatIpv4(uint32_t host_order) {
    in_addr a{};
    a.s_addr = htonl(host_order);
    char buf[INET_ADDRSTRLEN]{};
    return inet_ntop(AF_INET, &a, buf, sizeof buf) ? std::string(buf) : std::string{};
}

int OpenBeaconSocket(uint16_t port) {
    const int fd = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(port);
    if (bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof addr) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

int OpenSendSocket() { return socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0); }

bool SendUdp(int fd, const std::string &ip, uint16_t port, const void *data, size_t len) {
    if (fd < 0 || ip.empty()) return false;
    sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_port = htons(port);
    if (inet_pton(AF_INET, ip.c_str(), &dst.sin_addr) != 1) return false;
    return sendto(fd, data, len, 0, reinterpret_cast<const sockaddr *>(&dst), sizeof dst) == ssize_t(len);
}

struct OpenVRState {
    vr::IVRSystem *vr = nullptr;
    uint64_t next_retry_ns = 0;
    // As of the last Refresh: Steam Link's client is the scene app, and each side's real controller
    // (conf/vrdevices.h, IsHeld), k_unTrackedDeviceIndexInvalid for none.
    bool is_link = false;
    vr::TrackedDeviceIndex_t ctl_dev[2] = {vr::k_unTrackedDeviceIndexInvalid, vr::k_unTrackedDeviceIndexInvalid};

    bool Ensure(uint64_t now_ns) {
        if (vr) return true;
        if (now_ns < next_retry_ns) return false;
        vr::EVRInitError err = vr::VRInitError_None;
        vr = vr::VR_Init(&err, vr::VRApplication_Background);
        if (!vr) {
            next_retry_ns = now_ns + 5'000'000'000ull;
            return false;
        }
        return true;
    }

    void Shutdown() {
        if (vr) vr::VR_Shutdown(), vr = nullptr;
    }

    // What changes slowly, asked once a second: the scene app, and which devices are the controllers.
    void Refresh(uint64_t now_ns) {
        is_link = false;
        ctl_dev[0] = ctl_dev[1] = vr::k_unTrackedDeviceIndexInvalid;
        if (!Ensure(now_ns)) return;
        if (vr::VRApplications()) is_link = ftscene::Classify() == ftscene::Kind::Link;
        for (uint32_t d = 1; d < vr::k_unMaxTrackedDeviceCount; ++d) {
            if (vr->GetTrackedDeviceClass(d) != vr::TrackedDeviceClass_Controller) continue;
            char type[64] = {}, model[64] = {};
            vr->GetStringTrackedDeviceProperty(d, vr::Prop_ControllerType_String, type, sizeof type);
            vr->GetStringTrackedDeviceProperty(d, vr::Prop_ModelNumber_String, model, sizeof model);
            if (!ftdev::IsHeld(type, model)) continue;
            const auto role = vr->GetControllerRoleForTrackedDeviceIndex(d);
            const int side = role == vr::TrackedControllerRole_LeftHand  ? 0
                           : role == vr::TrackedControllerRole_RightHand ? 1
                                                                         : -1;
            if (side >= 0) ctl_dev[side] = d;
        }
    }

    struct Sample {
        bool head_valid = false;
        fthand::Pose head{};
        struct Ctl {
            bool valid = false;
            md::Vec3 pos{}, forward{0, 0, -1};
            double speed = 0;
        } ctl[2];
    };

    // The head's and the controllers' poses now: once per hands frame sent.
    Sample Poll() {
        Sample out;
        if (!vr) return out;
        vr::TrackedDevicePose_t poses[vr::k_unMaxTrackedDeviceCount]{};
        vr->GetDeviceToAbsoluteTrackingPose(vr::TrackingUniverseStanding, 0.0f, poses, vr::k_unMaxTrackedDeviceCount);
        const auto &hmd = poses[vr::k_unTrackedDeviceIndex_Hmd];
        if (hmd.bDeviceIsConnected && hmd.bPoseIsValid) {
            out.head = PoseFromOpenVR(hmd.mDeviceToAbsoluteTracking);
            out.head_valid = true;
        }
        for (int side = 0; side < 2; ++side) {
            const vr::TrackedDeviceIndex_t d = ctl_dev[side];
            if (d >= vr::k_unMaxTrackedDeviceCount || !poses[d].bDeviceIsConnected || !poses[d].bPoseIsValid) continue;
            const auto &m = poses[d].mDeviceToAbsoluteTracking;
            const auto &v = poses[d].vVelocity;
            out.ctl[side].valid = true;
            out.ctl[side].pos = {m.m[0][3], m.m[1][3], m.m[2][3]};
            out.ctl[side].forward = {-m.m[0][2], -m.m[1][2], -m.m[2][2]};
            out.ctl[side].speed = std::sqrt(double(v.v[0]) * v.v[0] + double(v.v[1]) * v.v[1] + double(v.v[2]) * v.v[2]);
        }
        return out;
    }
};

}  // namespace

int main(int argc, char **argv) {
    bool force_always = false;
    std::string cli_host;
    uint16_t cli_port = 0, cli_head_port = 0;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--always") == 0) force_always = true;
        else if (std::strcmp(argv[i], "--host") == 0 && i + 1 < argc) cli_host = argv[++i];
        else if (std::strcmp(argv[i], "--port") == 0 && i + 1 < argc) cli_port = ParsePort(argv[++i], 0);
        else if (std::strcmp(argv[i], "--head-port") == 0 && i + 1 < argc) cli_head_port = ParsePort(argv[++i], 0);
        else {
            std::fprintf(stderr, "Usage: %s [--always] [--host IP] [--port N] [--head-port N]\n", argv[0]);
            return 2;
        }
    }

    std::signal(SIGINT, OnSignal);
    std::signal(SIGTERM, OnSignal);

    fh::ShmFile hands_shm("hands", FH_HANDS_MAGIC, sizeof(fh_hands_t));
    fh::ShmFile gest_shm("gestures", FH_GESTURES_MAGIC, sizeof(fh_gestures_t));
    OpenVRState vr;
    fthand::HeldDetector held[2];

    int send_fd = OpenSendSocket();
    int beacon_fd = -1;
    uint16_t bound_head_port = 0;

    bool enabled = force_always;
    std::string host_opt = cli_host.empty() ? "auto" : cli_host;
    uint16_t port = cli_port ? cli_port : ftpcvr::wire::kDefaultPort;
    uint16_t head_port = cli_head_port ? cli_head_port : ftpcvr::wire::kDefaultHeadPort;

    ftpcvr::Discovery pc;       // the PC the beacons name
    uint32_t named_ip = 0;      // HANDS_PCVR_HOST's address (0: auto, or not an address)
    std::string bad_host;       // a HANDS_PCVR_HOST that isn't an address, once said

    uint64_t next_conf_ns = 0;
    uint64_t last_seq = 0;
    uint32_t out_seq = 0;
    uint64_t sent_pkts = 0;
    int last_mode = -1;
    std::string last_target;

    while (!g_stop.load()) {
        const uint64_t now_ns = MonoNs();

        // Reload ~/.config/frametop.conf once a second.
        if (now_ns >= next_conf_ns) {
            next_conf_ns = now_ns + 1'000'000'000ull;
            enabled = force_always || ft_conf::Setting("HANDS_PCVR", "0") == "1";
            if (cli_host.empty()) host_opt = ft_conf::Setting("HANDS_PCVR_HOST", "auto");
            const bool named = host_opt != "auto" && !host_opt.empty();
            const uint32_t ip = named ? ParseIpv4(host_opt) : 0;
            if (named && !ip && host_opt != bad_host) {
                std::printf("ft-handspcvr: HANDS_PCVR_HOST=%s is not an IPv4 address: nothing is sent\n", host_opt.c_str());
                std::fflush(stdout);
            }
            bad_host = named && !ip ? host_opt : std::string{};
            named_ip = ip;
            if (enabled) vr.Refresh(now_ns);
            if (!cli_port) port = ParsePort(ft_conf::Setting("HANDS_PCVR_PORT", ""), ftpcvr::wire::kDefaultPort);
            if (!cli_head_port)
                head_port = ParsePort(ft_conf::Setting("HANDS_PCVR_HEAD_PORT", ""), ftpcvr::wire::kDefaultHeadPort);

            if (enabled && (beacon_fd < 0 || bound_head_port != head_port)) {
                if (beacon_fd >= 0) close(beacon_fd);
                beacon_fd = OpenBeaconSocket(head_port);
                bound_head_port = beacon_fd >= 0 ? head_port : 0;
            } else if (!enabled && beacon_fd >= 0) {
                close(beacon_fd);
                beacon_fd = -1;
                bound_head_port = 0;
            }
        }

        // Drain incoming PC driver_fht beacons (non-blocking).
        if (beacon_fd >= 0) {
            uint8_t buf[256];
            sockaddr_in from{};
            socklen_t flen = sizeof from;
            for (int n = 0; n < 32; ++n) {
                flen = sizeof from;
                const ssize_t r = recvfrom(beacon_fd, buf, sizeof buf, 0, reinterpret_cast<sockaddr *>(&from), &flen);
                if (r <= 0) break;
                const auto b = ftpcvr::ParseBeacon(buf, size_t(r));
                if (!b.recognized) continue;
                pc.Take(ntohl(from.sin_addr.s_addr), named_ip, b, now_ns);
            }
        }

        if (!enabled) {
            if (last_mode != 0) {
                last_mode = 0;
                std::printf("ft-handspcvr: off (set HANDS_PCVR=1 in ~/.config/frametop.conf to enable)\n");
                std::fflush(stdout);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            continue;
        }

        const bool link_active = force_always || vr.is_link;
        std::string target_ip;
        if (host_opt != "auto" && !host_opt.empty()) {
            if (named_ip) target_ip = FormatIpv4(named_ip);
        } else if (const uint32_t ip = pc.Target(now_ns)) {
            target_ip = FormatIpv4(ip);
        }
        const bool stream = ftpcvr::ShouldStream(enabled, link_active, !target_ip.empty());
        const int mode = stream ? 2 : (link_active ? 1 : 0);
        if (mode != last_mode || target_ip != last_target) {
            last_mode = mode;
            last_target = target_ip;
            if (mode == 2) {
                std::printf("ft-handspcvr: streaming hands to PC %s:%u\n", target_ip.c_str(), unsigned(port));
            } else if (mode == 1) {
                std::printf("ft-handspcvr: Steam Link active, waiting for PC driver_fht beacon on UDP %u\n",
                            unsigned(head_port));
            } else {
                std::printf("ft-handspcvr: idle (waiting for Steam Link)\n");
            }
            std::fflush(stdout);
        }

        if (!stream) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            continue;
        }

        fh_hands_v3_t hands{};
        const bool have_hands = hands_shm.Read(&hands, sizeof hands, offsetof(fh_hands_t, seq));
        if (!have_hands || hands.v1.seq == last_seq) {
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
            continue;
        }
        last_seq = hands.v1.seq;

        const auto vr_s = vr.Poll();
        fh_gestures_t gest{};
        const bool have_gest = gest_shm.Read(&gest, sizeof gest, offsetof(fh_gestures_t, seq));

        // Update physical controller handover per side using room-space palm positions.
        const double now_s = double(now_ns) * 1e-9;
        uint8_t held_mask = 0;
        const uint8_t pc_ctl = pc.Controllers(now_ns);
        const auto pkt_pre = ftpcvr::BuildPacket(hands, hands_shm.Size(), have_gest ? &gest : nullptr,
                                                 vr_s.head_valid ? &vr_s.head : nullptr, vr_s.head_valid, 0, pc_ctl,
                                                 out_seq, now_ns);
        for (int s = 0; s < 2; ++s) {
            const bool palm_seen = pkt_pre.hands[s].tracked != 0 && (pkt_pre.flags & ftpcvr::wire::kRoomSpace);
            const auto &j0 = pkt_pre.hands[s].joints[0].pose;
            const md::Vec3 palm{j0.px, j0.py, j0.pz};
            if (held[s].Update(now_s, vr_s.ctl[s].valid, vr_s.ctl[s].pos, vr_s.ctl[s].forward, vr_s.ctl[s].speed,
                               palm_seen, palm)) {
                held_mask |= uint8_t(1u << s);
            }
        }

        ftpcvr::wire::Packet pkt = pkt_pre;
        for (int s = 0; s < 2; ++s)
            if (held_mask & (1u << s)) pkt.hands[s].flags |= ftpcvr::wire::kControllerHeld;
        ++out_seq;

        if (SendUdp(send_fd, target_ip, port, &pkt, sizeof pkt)) ++sent_pkts;
    }

    if (beacon_fd >= 0) close(beacon_fd);
    if (send_fd >= 0) close(send_fd);
    vr.Shutdown();
    std::printf("ft-handspcvr: stopped (%llu packets sent)\n", static_cast<unsigned long long>(sent_pkts));
    return 0;
}
