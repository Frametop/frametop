// VR-game skeletal hand streaming (HANDS_VR_GAMES=1) for ft-hands-ume.
//
// Smart auto-gating keeps UmeFrame's SteamVR skeletal driver (driver_fht) completely dormant on
// the Frametop desktop so it never fights ft_pointer for lasers or clicks:
//   - Off / no VR game (VrScene::None): sends nothing; driver_fht stays disconnected (priority -1000).
//   - Standalone Frame VR game (VrScene::Game): streams wire::Packet over localhost UDP 27870 to
//     the Frame's local driver_fht (full 31-bone XR_EXT_hand_tracking + controller handover) and
//     suppresses duplicate Frametop fh_gestures clicks.
//   - Steam Link PCVR (VrScene::Link): keeps the Frame's local driver_fht dormant (avoiding Steam
//     Link's "Unsupported controller type fht_hand" bug) and streams directly to an auto-discovered
//     or configured PC running UmeFrame's driver_fht, relaying local physical controller-held state.
#pragma once

#include <cstdint>
#include <string>

#include "backends/backend.h"
#include "common/config.h"
#include "common/udp.h"
#include "daemon/head_feed.h"
#include "fht/hand.h"
#include "fht/math.h"
#include "gestures/gestures.h"
#include "output/controller_handover.h"
#include "output/hand_processor.h"

namespace fht::vrgames {

enum class VrScene : uint8_t {
    None = 0,
    Game = 1,
    Link = 2,
};

struct VrGamesDecision {
    bool send_local = false;
    bool send_pc = false;
    bool suppress_frametop_gestures = false;
    bool unpark_for_game = false;

    bool operator==(const VrGamesDecision& o) const {
        return send_local == o.send_local && send_pc == o.send_pc &&
               suppress_frametop_gestures == o.suppress_frametop_gestures &&
               unpark_for_game == o.unpark_for_game;
    }
};

// Pure gating policy (unit-tested independently of OpenVR / sockets).
inline VrGamesDecision decide_gate(bool enabled, VrScene scene, bool dashboard_visible, bool pc_available) {
    VrGamesDecision d;
    if (!enabled || scene == VrScene::None) return d;
    if (scene == VrScene::Game) {
        // Keep streaming even if the in-game dashboard briefly opens so driver_fht never flaps
        // hand roles (SteamVR stops loading bindings after ~185 role reloads). driver_fht owns
        // in-game dashboard pinches while connected, so suppress Frametop gestures throughout.
        d.send_local = true;
        d.suppress_frametop_gestures = true;
        d.unpark_for_game = true;
        return d;
    }
    // VrScene::Link (Steam Link PCVR): keep local driver_fht dormant so vrlink.client only sees
    // real Frame controllers; stream directly to the PC's driver_fht if available.
    d.send_pc = pc_available;
    d.suppress_frametop_gestures = pc_available && !dashboard_visible;
    d.unpark_for_game = true;
    return d;
}

struct LocalControllerPose {
    bool valid = false;
    Vec3 pos{};
    Vec3 vel{};
    Vec3 dir{};
};

class VrGamesStreamer {
public:
    VrGamesStreamer();
    ~VrGamesStreamer();

    void configure(const Config& cfg);
    void set_enabled(bool enabled, const std::string& pc_host_opt = "auto", uint16_t port = wire::kDefaultPort,
                     uint16_t head_port = wire::kDefaultHeadPort);
    bool enabled() const { return enabled_; }

    // Evaluate gating for the current scene even when parked (used to decide unparking).
    VrGamesDecision peek(VrScene scene, bool dashboard_visible) const;

    // Process unsmoothed hands and send a wire::Packet when active.
    VrGamesDecision step(VrScene scene, bool dashboard_visible, const BackendOutput& raw, const Pose& head_pose,
                         bool head_valid, int64_t capture_ns, const LocalControllerPose ctl[2]);

    // Compact status tag for ft-hands-ume's periodic log line.
    std::string status_tag() const;

    void stop();

private:
    std::string resolve_pc_ip() const;
    void ensure_local_socket();
    void ensure_pc_socket(const std::string& ip);
    void log_mode_if_changed(const VrGamesDecision& d, VrScene scene, const std::string& pc_ip);

    bool enabled_ = false;
    std::string pc_host_opt_ = "auto";
    uint16_t port_ = wire::kDefaultPort;
    uint16_t head_port_ = wire::kDefaultHeadPort;

    HeadFeed head_feed_;
    bool head_feed_running_ = false;

    HandProcessor proc_[2];
    TwoHandPinch passthrough_;
    int64_t passthrough_until_ = 0;
    HeldDetector link_held_[2];

    UdpSocket local_sock_;
    bool local_sock_ok_ = false;
    UdpSocket pc_sock_;
    bool pc_sock_ok_ = false;
    std::string pc_connected_ip_;

    uint32_t seq_ = 0;
    uint64_t local_pkts_ = 0;
    uint64_t pc_pkts_ = 0;
    int last_mode_ = -1;  // -1 init, 0 idle, 1 local game, 2 pc link, 3 link waiting for pc
    std::string last_pc_ip_;
};

}  // namespace fht::vrgames
