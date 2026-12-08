#include "vr_games.h"

#include <chrono>
#include <cstdio>

#include "output/packet.h"

namespace fht::vrgames {

namespace {

std::string ipv4_to_string(uint32_t ip) {
    return std::to_string((ip >> 24) & 255u) + "." + std::to_string((ip >> 16) & 255u) + "." +
           std::to_string((ip >> 8) & 255u) + "." + std::to_string(ip & 255u);
}

bool palm_in_room(const wire::Hand& h, const Pose& head, bool head_valid, bool room_space, Vec3& out) {
    if (!h.tracked) return false;
    const wire::Pose& wp = h.joints[static_cast<int>(Joint::Palm)].pose;
    Vec3 p{wp.px, wp.py, wp.pz};
    if (!room_space && head_valid) p = transform(head, p);
    out = p;
    return true;
}

}  // namespace

VrGamesStreamer::VrGamesStreamer()
    : proc_{HandProcessor(Side::Left), HandProcessor(Side::Right)}, passthrough_(TwoHandPinchSettings{}) {}

VrGamesStreamer::~VrGamesStreamer() { stop(); }

void VrGamesStreamer::configure(const Config& cfg) {
    proc_[0].configure(cfg);
    proc_[1].configure(cfg);
    passthrough_.set_settings(TwoHandPinchSettings::from(cfg));
}

void VrGamesStreamer::stop() {
    if (head_feed_running_) {
        head_feed_.stop();
        head_feed_running_ = false;
    }
    if (local_sock_ok_) {
        local_sock_.close();
        local_sock_ok_ = false;
    }
    if (pc_sock_ok_) {
        pc_sock_.close();
        pc_sock_ok_ = false;
        pc_connected_ip_.clear();
    }
}

void VrGamesStreamer::set_enabled(bool enabled, const std::string& pc_host_opt, uint16_t port, uint16_t head_port) {
    const std::string want_host = pc_host_opt.empty() ? "auto" : pc_host_opt;
    const bool changed = (enabled != enabled_) || (want_host != pc_host_opt_) || (port != port_) ||
                         (head_port != head_port_);
    enabled_ = enabled;
    pc_host_opt_ = want_host;
    port_ = port ? port : wire::kDefaultPort;
    head_port_ = head_port ? head_port : wire::kDefaultHeadPort;

    if (!enabled_) {
        if (changed) {
            std::printf("ft-hands-ume: vr-games skeletal hands disabled (driver_fht dormant)\n");
            std::fflush(stdout);
        }
        stop();
        last_mode_ = -1;
        last_pc_ip_.clear();
        return;
    }

    if (changed) {
        std::printf("ft-hands-ume: vr-games skeletal hands enabled (port %u, pc_host=%s; dormant on desktop)\n",
                    static_cast<unsigned>(port_), pc_host_opt_.c_str());
        std::fflush(stdout);
        // Close sockets so any port/host change takes effect cleanly.
        if (local_sock_ok_) {
            local_sock_.close();
            local_sock_ok_ = false;
        }
        if (pc_sock_ok_) {
            pc_sock_.close();
            pc_sock_ok_ = false;
            pc_connected_ip_.clear();
        }
    }

    if (!head_feed_running_) {
        std::string err;
        if (head_feed_.start(head_port_, err)) {
            head_feed_running_ = true;
        } else if (changed) {
            std::fprintf(stderr, "ft-hands-ume: vr-games head/beacon listener on UDP %u failed: %s\n",
                         static_cast<unsigned>(head_port_), err.c_str());
        }
    }
}

std::string VrGamesStreamer::resolve_pc_ip() const {
    if (pc_host_opt_ == "off" || pc_host_opt_ == "none") return {};
    if (pc_host_opt_ != "auto") return pc_host_opt_;
    if (!head_feed_running_) return {};
    const uint32_t addr = head_feed_.pc_address();
    if (!addr) return {};
    return ipv4_to_string(addr);
}

void VrGamesStreamer::ensure_local_socket() {
    if (local_sock_ok_) return;
    std::string err;
    local_sock_ok_ = local_sock_.connect("127.0.0.1", port_, err);
    if (!local_sock_ok_) {
        std::fprintf(stderr, "ft-hands-ume: vr-games local UDP 127.0.0.1:%u failed: %s\n",
                     static_cast<unsigned>(port_), err.c_str());
    }
}

void VrGamesStreamer::ensure_pc_socket(const std::string& ip) {
    if (ip.empty()) return;
    if (pc_sock_ok_ && pc_connected_ip_ == ip) return;
    pc_sock_.close();
    pc_sock_ok_ = false;
    pc_connected_ip_.clear();
    std::string err;
    if (pc_sock_.connect(ip, port_, err)) {
        pc_sock_ok_ = true;
        pc_connected_ip_ = ip;
    } else {
        std::fprintf(stderr, "ft-hands-ume: vr-games PC UDP %s:%u failed: %s\n", ip.c_str(),
                     static_cast<unsigned>(port_), err.c_str());
    }
}

VrGamesDecision VrGamesStreamer::peek(VrScene scene, bool dashboard_visible) const {
    const std::string pc_ip = (enabled_ && scene == VrScene::Link) ? resolve_pc_ip() : std::string{};
    return decide_gate(enabled_, scene, dashboard_visible, !pc_ip.empty());
}

void VrGamesStreamer::log_mode_if_changed(const VrGamesDecision& d, VrScene scene, const std::string& pc_ip) {
    int mode = 0;
    if (d.send_local) mode = 1;
    else if (d.send_pc) mode = 2;
    else if (enabled_ && scene == VrScene::Link) mode = 3;

    if (mode == last_mode_ && (mode != 2 || pc_ip == last_pc_ip_)) return;
    last_mode_ = mode;
    last_pc_ip_ = pc_ip;

    if (mode == 1) {
        std::printf("ft-hands-ume: vr-games: standalone VR game detected -> streaming skeletal hands to local driver_fht (127.0.0.1:%u)\n",
                    static_cast<unsigned>(port_));
    } else if (mode == 2) {
        std::printf("ft-hands-ume: vr-games: Steam Link PCVR -> streaming skeletal hands directly to PC %s:%u (local driver_fht kept dormant)\n",
                    pc_ip.c_str(), static_cast<unsigned>(port_));
    } else if (mode == 3) {
        std::printf("ft-hands-ume: vr-games: Steam Link active (waiting for PC driver_fht beacon on UDP %u; local driver_fht kept dormant)\n",
                    static_cast<unsigned>(head_port_));
    } else if (enabled_) {
        std::printf("ft-hands-ume: vr-games: no VR game active -> driver_fht dormant (Frametop desktop controls active)\n");
    }
    std::fflush(stdout);
}

VrGamesDecision VrGamesStreamer::step(VrScene scene, bool dashboard_visible, const BackendOutput& raw,
                                      const Pose& head_pose, bool head_valid, int64_t capture_ns,
                                      const LocalControllerPose ctl[2]) {
    const std::string pc_ip = (enabled_ && scene == VrScene::Link) ? resolve_pc_ip() : std::string{};
    const VrGamesDecision d = decide_gate(enabled_, scene, dashboard_visible, !pc_ip.empty());
    if (!enabled_) return d;
    log_mode_if_changed(d, scene, pc_ip);

    if (!d.send_local && !d.send_pc) return d;

    const Pose head_id{};  // raw.hands joints are head-relative
    for (int s = 0; s < 2; ++s) proc_[s].set_room_head(head_valid, head_pose);
    proc_[0].block_dashboard(passthrough_.engaged());
    proc_[1].block_dashboard(passthrough_.engaged());

    wire::Packet p = make_packet(proc_[0].process(raw.hands[0], head_id), proc_[1].process(raw.hands[1], head_id),
                                 seq_++, capture_ns);

    // Two-hand open-palm pinch -> passthrough toggle bit (same convention as trackerd).
    {
        auto pinching = [&](int k) { return p.hands[k].tracked && proc_[k].palm_pinch(); };
        auto wrist = [&](int k) {
            const wire::Pose& w = p.hands[k].joints[1].pose;
            return Vec3{w.px, w.py, w.pz};
        };
        if (passthrough_.update(capture_ns, pinching(0), wrist(0), pinching(1), wrist(1))) {
            passthrough_until_ = capture_ns + 200'000'000;
        }
        if (capture_ns < passthrough_until_) p.hands[1].buttons |= wire::kPassthrough;
    }

    // Place packet into room space using the Frame's HMD pose at capture time.
    const bool room_space = head_valid;
    if (room_space) {
        auto place = [&](wire::Pose& w) {
            Pose q{{w.px, w.py, w.pz}, {w.qw, w.qx, w.qy, w.qz}};
            q = head_pose * q;
            w = {q.position.x, q.position.y, q.position.z, q.orientation.w, q.orientation.x, q.orientation.y,
                 q.orientation.z};
        };
        for (auto& h : p.hands) {
            if (!h.tracked) continue;
            place(h.aim);
            for (auto& j : h.joints) place(j.pose);
        }
        p.flags |= wire::kRoomSpace;
    }

    if (d.send_local) {
        const uint8_t held = head_feed_running_ ? (head_feed_.controller_held() & 3u) : 0u;
        for (int k = 0; k < 2; ++k)
            if (held & (1u << k)) p.hands[k].flags |= wire::kControllerHeld;
        ensure_local_socket();
        if (local_sock_ok_ && local_sock_.send(&p, sizeof(p))) ++local_pkts_;
    }

    if (d.send_pc) {
        // Detect physical Frame controllers directly via OpenVR poses so the PC's driver_fht yields
        // whenever a controller is held even though the Frame's local driver_fht stays dormant.
        const auto now = HandoverClock::now();
        for (int k = 0; k < 2; ++k) {
            Vec3 palm{};
            const bool seen = palm_in_room(p.hands[k], head_pose, head_valid, room_space, palm);
            const bool held = link_held_[k].update(now, ctl[k].valid, ctl[k].pos, ctl[k].vel, seen, palm, ctl[k].dir);
            if (held) p.hands[k].flags |= wire::kControllerHeld;
        }
        p.flags |= wire::kPcStreaming;
        const uint8_t pc_ctl = head_feed_running_ ? head_feed_.pc_controllers() : 0u;
        for (int k = 0; k < 2; ++k)
            if (pc_ctl & (1u << k)) p.hands[k].flags |= wire::kPcHasController;
        ensure_pc_socket(pc_ip);
        if (pc_sock_ok_ && pc_sock_.send(&p, sizeof(p))) ++pc_pkts_;
    }

    return d;
}

std::string VrGamesStreamer::status_tag() const {
    if (!enabled_) return {};
    if (last_mode_ == 1) return "vr:game(" + std::to_string(local_pkts_) + ")";
    if (last_mode_ == 2) return "vr:pc(" + last_pc_ip_ + "," + std::to_string(pc_pkts_) + ")";
    if (last_mode_ == 3) return "vr:link(no-pc)";
    return "vr:idle";
}

}  // namespace fht::vrgames
