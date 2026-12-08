#include "daemon/head_feed.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "fht/protocol.h"

namespace fht {

void HeadHistory::add(int64_t t, const Pose& p) {
    if (!h_.empty() && t <= h_.back().t) return;
    h_.push_back({t, p});
    while (!h_.empty() && t - h_.front().t > 1'000'000'000) h_.pop_front();
}

bool HeadHistory::at(int64_t t, Pose& out, int64_t max_gap) const {
    if (h_.empty()) return false;
    if (t >= h_.back().t) {
        if (t - h_.back().t > max_gap) return false;
        out = h_.back().p;
        return true;
    }
    if (t <= h_.front().t) {
        if (h_.front().t - t > max_gap) return false;
        out = h_.front().p;
        return true;
    }
    for (size_t i = h_.size() - 1; i > 0; --i) {
        const Entry& a = h_[i - 1];
        const Entry& b = h_[i];
        if (t < a.t) continue;
        if (b.t - a.t > 2 * max_gap) return false;
        float f = b.t > a.t ? static_cast<float>(double(t - a.t) / double(b.t - a.t)) : 1.0f;
        Quat qa = a.p.orientation, qb = b.p.orientation;
        if (qa.w * qb.w + qa.x * qb.x + qa.y * qb.y + qa.z * qb.z < 0) qb = {-qb.w, -qb.x, -qb.y, -qb.z};
        Quat q{qa.w + (qb.w - qa.w) * f, qa.x + (qb.x - qa.x) * f, qa.y + (qb.y - qa.y) * f, qa.z + (qb.z - qa.z) * f};
        float n = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
        out.orientation = {q.w / n, q.x / n, q.y / n, q.z / n};
        out.position = a.p.position + (b.p.position - a.p.position) * f;
        return true;
    }
    return false;
}

int64_t ClockMap::map(int64_t remote, int64_t local) {
    int64_t d = local - remote;
    constexpr int64_t kBlock = 3'000'000'000;  // keep the minimum over the last 3-6 s (follows drift, forgets spikes)
    if (!have_ || local - block_start_ > 2 * kBlock || d < offset_ - 1'000'000'000 || d > offset_ + 1'000'000'000) {
        // First pose, a long gap or the sender restarted: start over.
        have_ = true;
        offset_ = cur_min_ = prev_min_ = d;
        block_start_ = local;
    } else {
        if (local - block_start_ > kBlock) {
            prev_min_ = cur_min_;
            cur_min_ = d;
            block_start_ = local;
        }
        cur_min_ = std::min(cur_min_, d);
        offset_ = std::min(cur_min_, prev_min_);
    }
    return remote + offset_;
}

bool HeadFeed::controller_pos(int side, Vec3& out) const {
    int64_t now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                      std::chrono::steady_clock::now().time_since_epoch()).count();
    if (now - held_at_.load() >= 1'000'000'000) return false;
    std::lock_guard<std::mutex> l(m_);
    if (!(ctl_valid_ & (1 << side))) return false;
    out = ctl_pos_[side];
    return true;
}

uint8_t HeadFeed::controller_held() const {
    int64_t now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                      std::chrono::steady_clock::now().time_since_epoch()).count();
    return now - held_at_.load() < 1'000'000'000 ? held_.load() : 0;
}

bool HeadFeed::pc_streaming() const {
    int64_t now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                      std::chrono::steady_clock::now().time_since_epoch()).count();
    int64_t at = pc_pose_at_.load();
    // Its head poses, or its announcements: the PC's driver announces itself ~0.7 s before Steam Link first looks
    // at the Frame's hand roles, while its head poses only start once the headset is tracked there.
    return (at != 0 && now - at < 2'000'000'000) || pc_address(5'000'000'000) != 0;
}

// Only from the PC's current head poses: its announcements alone (a new session's first ~second) would otherwise
// report the previous session's controllers. A tester's Frame was told "the PC has both controllers" for 0.8 s at a
// stream start when the restarted PC had none (2026-12-03), which in streaming_hands = controllers would have let
// the hands take their roles just as Steam Link looked.
uint8_t HeadFeed::pc_controllers() const {
    int64_t now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                      std::chrono::steady_clock::now().time_since_epoch()).count();
    int64_t at = pc_pose_at_.load();
    return at != 0 && now - at < 2'000'000'000 ? pc_ctl_.load() : 0;
}

std::string HeadFeed::clock_note() const {
    std::lock_guard<std::mutex> l(m_);
    if (clock_.same_clock()) return "same clock";
    char b[64];
    std::snprintf(b, sizeof(b), "PC clock, mapped (offset %+.1f s)", clock_.offset_ns() * 1e-9);
    return b;
}

bool HeadFeed::start(uint16_t port, std::string& error) {
    if (!sock_.bind(port, error)) return false;
    run_ = true;
    th_ = std::thread([this] { loop(); });
    return true;
}

void HeadFeed::stop() {
    if (!run_.exchange(false)) return;
    sock_.close();
    if (th_.joinable()) th_.join();
}

bool HeadFeed::at(int64_t t, Pose& out) const {
    std::lock_guard<std::mutex> l(m_);
    return hist_.at(t, out);
}

uint32_t HeadFeed::pc_address(int64_t max_age_ns) const {
    int64_t now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                      std::chrono::steady_clock::now().time_since_epoch()).count();
    int64_t at = pc_at_.load();
    return at != 0 && now - at < max_age_ns ? pc_addr_.load() : 0;
}

std::vector<uint32_t> peers_from_proc_net(const std::string& text) {
    // Lines: "  sl  local_address rem_address   st ...", addresses as hex with the port after ':'. IPv4 is one 32-bit
    // word printed as the machine stores it (little-endian here: 0100007F = 127.0.0.1); IPv6 is four such words, and
    // an IPv4-mapped address (::ffff:a.b.c.d) has the IPv4 word last.
    std::vector<uint32_t> out;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(pos, end - pos);
        pos = end + 1;
        char local[64], remote[64];
        if (std::sscanf(line.c_str(), " %*d: %63s %63s", local, remote) != 2) continue;
        std::string r(remote);
        size_t colon = r.find(':');
        if (colon == std::string::npos) continue;
        std::string hex = r.substr(0, colon);
        if (hex.size() == 32) {
            if (hex.compare(0, 24, "0000000000000000FFFF0000") != 0) continue;  // real IPv6: not a PC we heard
            hex = hex.substr(24);
        }
        if (hex.size() != 8) continue;
        uint32_t v = static_cast<uint32_t>(std::strtoul(hex.c_str(), nullptr, 16));
        uint32_t a = (v & 0xFF) << 24 | ((v >> 8) & 0xFF) << 16 | ((v >> 16) & 0xFF) << 8 | v >> 24;
        if (a == 0 || (a >> 24) == 127) continue;
        if (std::find(out.begin(), out.end(), a) == out.end()) out.push_back(a);
    }
    return out;
}

std::vector<uint32_t> HeadFeed::connected_peers() {
    std::vector<uint32_t> all;
    for (const char* f : {"/proc/net/tcp", "/proc/net/udp", "/proc/net/tcp6", "/proc/net/udp6"}) {
        FILE* fp = std::fopen(f, "r");
        if (!fp) continue;
        std::string text;
        char buf[4096];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof(buf), fp)) > 0) text.append(buf, n);
        std::fclose(fp);
        for (uint32_t a : peers_from_proc_net(text))
            if (std::find(all.begin(), all.end(), a) == all.end()) all.push_back(a);
    }
    return all;
}

bool HeadFeed::switch_pc(uint32_t current, bool current_fresh, uint32_t candidate, bool current_connected,
                         bool candidate_connected) {
    if (candidate == current || current == 0 || !current_fresh) return true;
    return candidate_connected && !current_connected;
}

void HeadFeed::loop() {
    char buf[256];
    int64_t local_last = 0;  // last pose from SteamVR on this Frame
    while (run_) {
        uint32_t from = 0;
        int n = sock_.recv(buf, sizeof(buf), 100, &from);
        if (n <= 0) continue;
        bool remote = from != 0 && (from >> 24) != 127;
        auto heard_pc = [&] {
            int64_t t = std::chrono::duration_cast<std::chrono::nanoseconds>(
                            std::chrono::steady_clock::now().time_since_epoch()).count();
            uint32_t cur = pc_addr_.load();
            bool fresh = cur != 0 && t - pc_at_.load() < 5'000'000'000;
            if (from != cur && fresh) {  // another PC while ours is still announcing: only for the one we stream from
                if (t - peers_at_ > 2'000'000'000) {
                    peers_ = connected_peers();
                    peers_at_ = t;
                }
                auto has = [&](uint32_t a) { return std::find(peers_.begin(), peers_.end(), a) != peers_.end(); };
                if (!switch_pc(cur, fresh, from, has(cur), has(from))) return;
            }
            pc_addr_ = from;
            pc_at_ = t;
        };
        if (n == static_cast<int>(sizeof(wire::Hello))) {
            wire::Hello hi{};
            std::memcpy(&hi, buf, sizeof(hi));
            if (hi.magic == wire::kHelloMagic && remote) heard_pc();
            continue;
        }
        if (n != static_cast<int>(sizeof(wire::HeadPose)) && n != static_cast<int>(wire::kHeadPoseV1Size)) continue;
        if (remote && std::memcmp(buf, &wire::kHeadMagic, 4) == 0) heard_pc();
        wire::HeadPose h{};
        std::memcpy(&h, buf, static_cast<size_t>(n));
        if (n == static_cast<int>(wire::kHeadPoseV1Size)) h.controller_pos_valid = 0;  // older driver: no positions
        if (h.magic != wire::kHeadMagic || h.size != n || !h.valid) continue;
        Pose p{{h.pose.px, h.pose.py, h.pose.pz}, {h.pose.qw, h.pose.qx, h.pose.qy, h.pose.qz}};
        int64_t now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                          std::chrono::steady_clock::now().time_since_epoch()).count();
        // Over Steam Link both the Frame's own SteamVR and the PC's send head poses. Prefer the Frame's (same
        // clock, no network); use the PC's only while the Frame's aren't arriving.
        if (last_any_ != 0 && now - last_any_ > 1'000'000'000) ++resumes_;
        last_any_ = now;
        bool local = (from >> 24) == 127;
        if (local) {
            local_last = now;
            held_ = h.controller_held;
            held_at_ = now;
            std::lock_guard<std::mutex> l(m_);
            ctl_valid_ = h.controller_pos_valid;
            for (int k = 0; k < 2; ++k) ctl_pos_[k] = {h.controller_pos[k][0], h.controller_pos[k][1], h.controller_pos[k][2]};
        }
        if (!local && pc_addr_.load() != 0 && from != pc_addr_.load()) continue;  // another setup's PC
        if (!local) {  // our PC, tracking the headset: streaming
            pc_ctl_ = h.pc_controllers;
            pc_pose_at_ = now;
        }
        if (!local && now - local_last < 1'000'000'000) continue;  // the Frame's own poses are arriving: use those
        std::lock_guard<std::mutex> l(m_);
        if (local != from_local_ && !hist_.empty()) hist_.clear();  // switched source: different clock
        from_local_ = local;
        hist_.add(clock_.map(h.timestamp_ns, now), p);
        ++count_;
    }
}

}  // namespace fht
