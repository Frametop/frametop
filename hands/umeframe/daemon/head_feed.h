// Head poses from the fht SteamVR driver (on the PC over Steam Link, or on the Frame), kept for a second so the tracker can ask
// "where was the head when this camera frame was taken". Lets UmeTrack track in room space: turning your head then
// doesn't look like the hand moving.
#pragma once
#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "common/udp.h"
#include "fht/math.h"

namespace fht {

class HeadHistory {
public:
    void add(int64_t t_ns, const Pose& world_from_head);
    // Interpolated pose at t (CLOCK_MONOTONIC). False if no pose within `max_gap_ns` of t.
    bool at(int64_t t_ns, Pose& out, int64_t max_gap_ns = 50'000'000) const;
    size_t size() const { return h_.size(); }
    bool empty() const { return h_.empty(); }
    void clear() { h_.clear(); }

private:
    struct Entry {
        int64_t t;
        Pose p;
    };
    std::deque<Entry> h_;
};

// Maps the sender's clock to ours. Over Steam Link the head poses come from the PC, whose clock isn't the Frame's:
// offset = smallest (arrival here - sender time) seen in the last few seconds, i.e. clock difference plus the
// fastest network trip. Works unchanged when the sender is on this machine (offset ~0).
class ClockMap {
public:
    // Returns the sender time in our clock.
    int64_t map(int64_t remote_ns, int64_t local_arrival_ns);
    int64_t offset_ns() const { return offset_; }
    bool same_clock() const { return offset_ > -2'000'000 && offset_ < 20'000'000; }

private:
    int64_t offset_ = 0, cur_min_ = 0, prev_min_ = 0, block_start_ = 0;
    bool have_ = false;
};

// Remote IPv4 addresses (host order, a.b.c.d = a << 24 | ...) of this machine's open connections, from the text of
// /proc/net/tcp, udp, tcp6 or udp6 (IPv4-mapped IPv6 included). Used to tell which of several PCs announcing
// themselves is the one this Frame streams from: Steam Link has a connection open to it.
std::vector<uint32_t> peers_from_proc_net(const std::string& text);

class HeadFeed {
public:
    ~HeadFeed() { stop(); }
    bool start(uint16_t port, std::string& error);
    void stop();
    bool at(int64_t t_ns, Pose& out) const;
    // Poses received since the last call.
    uint64_t take_count() { return count_.exchange(0); }
    // How many times poses came back after a pause of over 1 s (headset woke up, SteamVR restarted).
    int resumes() const { return resumes_.load(); }
    // Hands holding a controller, as the Frame's own driver sees it (bit 0 left, bit 1 right); 0 if it went quiet.
    uint8_t controller_held() const;
    // Streaming to a PC (or about to): valid head poses from the PC we use within the last 2 s, or its announcement
    // within the last 5 s (a PC running SteamVR with our driver).
    bool pc_streaming() const;
    // Which hands the PC has a controller for (bit 0 left, bit 1 right), as its driver last said; 0 if not streaming.
    uint8_t pc_controllers() const;
    // Where that controller is (world, as head poses), if the driver sent it; false if unknown or gone quiet.
    bool controller_pos(int side, Vec3& out) const;
    // The PC running our driver (IPv4, host byte order), from its hello or its head poses, if heard from within
    // max_age_ns; 0 if not.
    uint32_t pc_address(int64_t max_age_ns = 10'000'000'000) const;
    // Which PC to use when several announce themselves (two setups on one network): the current one while it keeps
    // announcing (5 s); otherwise, or if this Frame has a connection open to another one and none to the current one
    // (Steam Link streams from it), that one. No settings needed.
    static bool switch_pc(uint32_t current, bool current_fresh, uint32_t candidate, bool current_connected,
                          bool candidate_connected);
    // "same clock" or "PC clock, offset ..." for the log.
    std::string clock_note() const;

private:
    void loop();
    UdpSocket sock_;
    std::thread th_;
    std::atomic<bool> run_{false};
    std::atomic<uint64_t> count_{0};
    std::atomic<int> resumes_{0};
    std::atomic<uint8_t> held_{0};
    std::atomic<int64_t> held_at_{0};
    std::atomic<uint8_t> pc_ctl_{0};
    std::atomic<int64_t> pc_pose_at_{0};
    Vec3 ctl_pos_[2]{};
    uint8_t ctl_valid_ = 0;  // guarded by m_
    int64_t last_any_ = 0;
    std::vector<uint32_t> connected_peers();  // all of /proc/net, for picking the PC (switch_pc)
    std::vector<uint32_t> peers_;              // the last connected_peers() (loop thread only)
    int64_t peers_at_ = 0;
    mutable std::mutex m_;
    HeadHistory hist_;
    ClockMap clock_;
    bool from_local_ = true;
    std::atomic<uint32_t> pc_addr_{0};
    std::atomic<int64_t> pc_at_{0};
};

}  // namespace fht
