#include "bridge.h"

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

#include "backends/mediapipe/hand_fusion.h"

namespace fht::bridge {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDeg = kPi / 180.0f;

// Capsule layout identical to hands/track/io.cpp (Frametop cutouts).
constexpr int kThumbSegs[][2] = {{0, 1}, {1, 2}, {2, 3}, {3, 4}};
constexpr int kFingerSegs[][2] = {{5, 6}, {6, 7}, {7, 8}, {9, 10}, {10, 11}, {11, 12},
                                  {13, 14}, {14, 15}, {15, 16}, {17, 18}, {18, 19}, {19, 20}};
constexpr int kPalmSegs[][2] = {{0, 5}, {0, 9}, {0, 13}, {0, 17}, {5, 9}, {9, 13}, {13, 17}, {1, 5}};
constexpr float kThumbR = 0.0095f, kFingerR = 0.0085f, kPalmR = 0.015f;
constexpr float kArmR0 = 0.028f, kArmR1 = 0.034f, kArmLen = 0.16f, kMargin = 0.004f, kNear = 0.12f;

void put_capsule(fh_capsule_t* caps, uint32_t& n, Vec3 a, Vec3 b, float ra, float rb) {
    if (n >= FH_HANDS_MAX_CAPSULES) return;
    const float za = -a.z - kNear, zb = -b.z - kNear;
    if (za < 0 && zb < 0) return;
    if (za < 0 || zb < 0) {
        const float t = za / (za - zb);
        const Vec3 m = a + (b - a) * t;
        const float rm = ra + (rb - ra) * t;
        if (za < 0) a = m, ra = rm;
        else b = m, rb = rm;
    }
    fh_capsule_t& c = caps[n++];
    c.a[0] = a.x, c.a[1] = a.y, c.a[2] = a.z;
    c.b[0] = b.x, c.b[1] = b.y, c.b[2] = b.z;
    c.ra = ra + kMargin;
    c.rb = rb + kMargin;
}

// MediaPipe index 0..20 -> OpenXR Joint enum index.
constexpr Joint kMpToXr[21] = {
    Joint::Wrist,
    Joint::ThumbMetacarpal, Joint::ThumbProximal, Joint::ThumbDistal, Joint::ThumbTip,
    Joint::IndexProximal, Joint::IndexIntermediate, Joint::IndexDistal, Joint::IndexTip,
    Joint::MiddleProximal, Joint::MiddleIntermediate, Joint::MiddleDistal, Joint::MiddleTip,
    Joint::RingProximal, Joint::RingIntermediate, Joint::RingDistal, Joint::RingTip,
    Joint::LittleProximal, Joint::LittleIntermediate, Joint::LittleDistal, Joint::LittleTip,
};

// Finger curl ratios (tip distance from wrist / knuckle distance from wrist) from 21 MediaPipe points.
bool finger_curls(const std::array<Vec3, 21>& mp, float out[4]) {
    static constexpr int kKnuckle[4] = {5, 9, 13, 17};
    static constexpr int kTip[4] = {8, 12, 16, 20};
    for (int f = 0; f < 4; ++f) {
        const float k = distance(mp[kKnuckle[f]], mp[0]);
        if (k < 1e-4f) return false;
        out[f] = distance(mp[kTip[f]], mp[0]) / k;
    }
    return true;
}

Vec3 palm_center(const std::array<Vec3, 21>& mp) {
    return (mp[0] + mp[5] + mp[9] + mp[13] + mp[17]) * 0.2f;
}

Vec3 pinch_anchor(const std::array<Vec3, 21>& mp) { return (mp[5] + mp[9]) * 0.5f; }

void put_vec3(float out[3], Vec3 v) { out[0] = v.x, out[1] = v.y, out[2] = v.z; }

// Note: fht::Quat is {w, x, y, z}, while fh_joint_t::q and fh_hands_src_t::head_q are {x, y, z, w}!
void put_quat_xyzw(float out[4], Quat q) {
    out[0] = q.x;
    out[1] = q.y;
    out[2] = q.z;
    out[3] = q.w;
}

bool file_readable(const std::string& p) { return access(p.c_str(), R_OK) == 0; }

std::string expand_home(const std::string& p) {
    if (p.rfind("~/", 0) == 0) {
        const char* home = std::getenv("HOME");
        if (home && *home) return std::string(home) + p.substr(1);
    }
    return p;
}

}  // namespace

// ---------------------------------------------------------------- UmeHeadHistory

void UmeHeadHistory::add(int64_t t_ns, const Pose& world_from_head) {
    if (!entries_.empty() && t_ns <= entries_.back().t_ns) return;
    entries_.push_back({t_ns, world_from_head});
    while (entries_.size() > 2 && t_ns - entries_.front().t_ns > 1'000'000'000LL) entries_.pop_front();
}

bool UmeHeadHistory::at(int64_t t_ns, Pose& out) const {
    if (entries_.empty()) return false;
    if (entries_.size() == 1) {
        if (std::llabs(t_ns - entries_.front().t_ns) > 50'000'000LL) return false;
        out = entries_.front().pose;
        return true;
    }
    if (t_ns < entries_.front().t_ns - 50'000'000LL) return false;
    if (t_ns <= entries_.front().t_ns) {
        out = entries_.front().pose;
        return true;
    }
    if (t_ns >= entries_.back().t_ns) {
        if (t_ns - entries_.back().t_ns > 100'000'000LL) return false;
        out = entries_.back().pose;
        return true;
    }
    for (size_t i = entries_.size() - 1; i > 0; --i) {
        const Entry& a = entries_[i - 1];
        const Entry& b = entries_[i];
        if (t_ns < a.t_ns) continue;
        const double span = static_cast<double>(b.t_ns - a.t_ns);
        const float f = span > 0.0 ? std::clamp(static_cast<float>((t_ns - a.t_ns) / span), 0.0f, 1.0f) : 1.0f;
        out.position = lerp(a.pose.position, b.pose.position, f);
        out.orientation = PoweredOneEuroQuat::slerp(a.pose.orientation, b.pose.orientation, f);
        return true;
    }
    return false;
}

// ---------------------------------------------------------------- RoomHandSmoother

RoomHandSmoother::RoomHandSmoother(const std::string& preset) { set_preset(preset); }

void RoomHandSmoother::set_preset(const std::string& preset) {
    if (preset == "off" || preset == "none" || preset == "0") {
        enabled_ = false;
        return;
    }
    enabled_ = true;
    preset_ = meta_hand_filter_preset(preset);
    for (int s = 0; s < 2; ++s) {
        side_[s].root_pos.set_params(preset_.root_pos);
        side_[s].root_rot.set_params(preset_.root_rot);
        for (auto& j : side_[s].joint_rot) j.set_params(preset_.joint_rot);
    }
}

void RoomHandSmoother::reset(int side) {
    SideFilter& sf = side_[side ? 1 : 0];
    sf.ready = false;
    sf.root_pos.reset();
    sf.root_rot.reset();
    for (auto& j : sf.joint_rot) j.reset();
}

void RoomHandSmoother::rebuild_chains(std::array<Vec3, kJointCount>& lp, const std::array<Quat, kJointCount>& lq) {
    auto chain = [&](Joint first, int count) {
        const int a = static_cast<int>(first);
        float len[5] = {};
        for (int k = 1; k < count; ++k) len[k] = length(lp[a + k] - lp[a + k - 1]);
        for (int k = 1; k < count; ++k) lp[a + k] = lp[a + k - 1] + rotate(lq[a + k - 1], Vec3{0, 0, -len[k]});
    };
    chain(Joint::ThumbMetacarpal, 4);
    for (Joint f : {Joint::IndexMetacarpal, Joint::MiddleMetacarpal, Joint::RingMetacarpal, Joint::LittleMetacarpal})
        chain(f, 5);
}

HandState RoomHandSmoother::filter(int side, const HandState& hand, const Pose& world_from_head, bool head_valid) {
    if (!hand.tracked) {
        reset(side);
        return hand;
    }
    if (!enabled_) return hand;

    SideFilter& sf = side_[side ? 1 : 0];
    if (!sf.ready) {
        sf.root_pos.reset();
        sf.root_rot.reset();
        for (auto& j : sf.joint_rot) j.reset();
        sf.ready = true;
    }

    const Pose wfh = head_valid ? world_from_head : Pose{};
    const Pose hfw = inverse(wfh);

    HandState room = hand;
    for (int j = 0; j < kJointCount; ++j) room.joints[j].pose = wfh * hand.joints[j].pose;

    const int wi = static_cast<int>(Joint::Wrist);
    const Pose wrist = room.joints[wi].pose;
    const Quat inv_w = conjugate(wrist.orientation);
    std::array<Vec3, kJointCount> lp{};
    std::array<Quat, kJointCount> lq{};
    for (int j = 0; j < kJointCount; ++j) {
        lp[j] = rotate(inv_w, room.joints[j].pose.position - wrist.position);
        lq[j] = inv_w * room.joints[j].pose.orientation;
        if (j != wi) lq[j] = sf.joint_rot[j].filter(lq[j], hand.timestamp_ns);
    }
    rebuild_chains(lp, lq);
    const Vec3 wp = sf.root_pos.filter(wrist.position, hand.timestamp_ns);
    const Quat wq = sf.root_rot.filter(wrist.orientation, hand.timestamp_ns);
    lq[wi] = Quat{};

    HandState out = hand;
    for (int j = 0; j < kJointCount; ++j) {
        const Pose p_room{wp + rotate(wq, lp[j]), wq * lq[j]};
        out.joints[j].pose = hfw * p_room;
    }
    return out;
}

// ---------------------------------------------------------------- UmeHandPublisher

Vec3 UmeHandPublisher::arm_elbow(Vec3 wrist, Vec3 mid_knuckle, int side_sign, float forearm_m, Vec3 up) {
    // Same arm geometry as Frametop hands/track/skeleton.cpp Skeleton::elbow().
    const Vec3 neck{0.0f, -0.12f, 0.08f};
    constexpr float kShoulderW = 0.18f, kShoulderD = 0.06f, kUpper = 1.5f;
    constexpr float kSwivel = -3.0f * kDeg, kMaxBend = 75.0f * kDeg;
    up = normalize(up, {0, 1, 0});
    Vec3 fwd{0, 0, -1};
    fwd = fwd - up * dot(fwd, up);
    const Vec3 torso = length(fwd) > 1e-3f ? normalize(fwd) : Vec3{0, 0, -1};
    const Vec3 right = normalize(cross(torso, up), {1, 0, 0});
    const Vec3 S = neck + right * (static_cast<float>(side_sign) * kShoulderW) - up * kShoulderD;
    const float F = forearm_m, U = kUpper * forearm_m;
    const Vec3 v = wrist - S;
    const float d = length(v);
    const Vec3 stub = normalize(wrist - mid_knuckle, {0, 0, 1});
    Vec3 dir = stub;
    if (d > 1e-3f) {
        const Vec3 n = v * (1.0f / d);
        const float dd = std::clamp(d, std::fabs(U - F) + 1e-4f, U + F - 1e-4f);
        const float a = (U * U - F * F + dd * dd) / (2.0f * dd);
        const float rho = std::sqrt(std::max(U * U - a * a, 0.0f));
        const Vec3 C = S + n * a;
        Vec3 down = -up;
        down = down - n * dot(n, down);
        if (length(down) > 1e-6f) {
            const Vec3 v0 = normalize(down);
            Vec3 v1 = cross(n, v0) * static_cast<float>(side_sign);
            if (dot(v1, right) * static_cast<float>(side_sign) < 0.0f) v1 = -v1;
            const Vec3 E = C + (v0 * std::cos(kSwivel) + v1 * std::sin(kSwivel)) * rho;
            if (length(E - wrist) > 1e-6f) dir = normalize(E - wrist);
        }
    }
    const float cos_b = std::clamp(dot(dir, stub), -1.0f, 1.0f);
    const float bend = std::acos(cos_b);
    if (bend > kMaxBend) {
        const Vec3 perp = normalize(dir - stub * dot(dir, stub), {0, 1, 0});
        dir = stub * std::cos(kMaxBend) + perp * std::sin(kMaxBend);
    }
    return wrist + dir * F;
}

void UmeHandPublisher::fill_hand_records(const HandSnapshot& snap, uint64_t capture_ns, Vec3 vel_fast, Vec3 angvel_fast,
                                         Vec3 vel_slow, Vec3 angvel_slow, fh_hand_t& out_v1, fh_hand_fit_t& out_fit,
                                         fh_hand_motion_t& out_motion, fh_capsule_t* capsules, uint32_t& ncaps) {
    std::memset(&out_v1, 0, sizeof(out_v1));
    std::memset(&out_fit, 0, sizeof(out_fit));
    std::memset(&out_motion, 0, sizeof(out_motion));
    const HandState& h = snap.hand;
    const bool is_right = h.side == Side::Right;
    const std::array<Vec3, 21> mp = mediapipe::from_openxr(h);

    out_v1.id = snap.id;
    out_v1.flags = (is_right ? uint32_t(FH_HAND_RIGHT) : 0u) | (h.views >= 2 ? uint32_t(FH_HAND_STEREO) : 0u);
    out_v1.confidence = std::clamp(h.confidence, 0.0f, 1.0f);
    for (int i = 0; i < 21; ++i) put_vec3(out_v1.pts[i], mp[i]);

    const uint32_t first_cap = ncaps;
    for (auto& b : kThumbSegs) put_capsule(capsules, ncaps, mp[b[0]], mp[b[1]], kThumbR, kThumbR);
    for (auto& b : kFingerSegs) put_capsule(capsules, ncaps, mp[b[0]], mp[b[1]], kFingerR, kFingerR);
    for (auto& b : kPalmSegs) put_capsule(capsules, ncaps, mp[b[0]], mp[b[1]], kPalmR, kPalmR);
    const Vec3 arm_dir = mp[0] - mp[9];
    const float arm_n = length(arm_dir);
    if (arm_n > 0.02f) put_capsule(capsules, ncaps, mp[0], mp[0] + arm_dir * (kArmLen / arm_n), kArmR0, kArmR1);
    out_v1.ncapsules = ncaps - first_cap;

    // v2: skeleton fit record (fh_hand_fit_t)
    out_fit.id = snap.id;
    out_fit.flags = uint32_t(FH_FIT_VALID) | uint32_t(FH_FIT_ELBOW_HEAD_UP) |
                    (is_right ? uint32_t(FH_FIT_RIGHT) : 0u) | (snap.settled ? uint32_t(FH_FIT_SETTLED) : 0u);
    out_fit.tracked_ns = capture_ns;
    for (int i = 0; i < 21; ++i) {
        const JointPose& jp = h.joints[static_cast<int>(kMpToXr[i])];
        put_vec3(out_fit.joints[i].p, jp.pose.position);
        out_fit.joints[i].radius = jp.radius;
        put_quat_xyzw(out_fit.joints[i].q, jp.pose.orientation);
    }
    for (int b = 0; b < 20; ++b) {
        const int parent = (b % 4 == 0) ? 0 : b;
        out_fit.bone_len[b] = distance(mp[parent], mp[b + 1]);
    }
    const float palm_len = std::max(distance(mp[0], mp[9]), 0.05f);
    const Vec3 elbow = arm_elbow(mp[0], mp[9], is_right ? +1 : -1, 2.8f * palm_len, {0, 1, 0});
    put_vec3(out_fit.elbow, elbow);
    out_fit.elbow_conf = 0.0f;
    put_vec3(out_fit.pinch_point, pinch_anchor(mp));
    put_vec3(out_fit.contact, (mp[4] + mp[8]) * 0.5f);
    out_fit.pinch_d[0] = distance(mp[4], mp[8]);
    out_fit.pinch_d[1] = distance(mp[4], mp[12]);
    out_fit.fit_rms = h.sigma;
    out_fit.settled = snap.settled ? 1.0f : 0.5f;
    put_vec3(out_fit.vel_head, vel_slow);
    put_vec3(out_fit.angvel_head, angvel_slow);

    // v4: motion record
    out_motion.id = snap.id;
    out_motion.flags = FH_MOTION_VALID;
    put_vec3(out_motion.vel, vel_fast);
    put_vec3(out_motion.angvel, angvel_fast);
    out_motion.views = static_cast<uint32_t>(std::max(0, h.views));
}

bool UmeHandPublisher::open(const std::string& run_dir, std::string& err) {
    const std::string path = run_dir + "/hands";
    const int fd = ::open(path.c_str(), O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0 || ftruncate(fd, sizeof(fh_hands_v4_t)) < 0) {
        if (fd >= 0) ::close(fd);
        err = path + ": " + std::strerror(errno);
        return false;
    }
    void* m = mmap(nullptr, sizeof(fh_hands_v4_t), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    ::close(fd);
    if (m == MAP_FAILED) {
        err = path + ": can't map it";
        return false;
    }
    use(static_cast<fh_hands_v4_t*>(m));
    return true;
}

void UmeHandPublisher::use(fh_hands_v4_t* mem) {
    file_ = mem;
    out_ = &file_->v1;
    const bool existing = !std::memcmp(out_->magic, FH_HANDS_MAGIC, 8);
    const uint64_t prev_seq = existing ? __atomic_load_n(&out_->seq, __ATOMIC_ACQUIRE) / 2 : 0;
    std::memset(file_, 0, sizeof(*file_));
    seq_ = prev_seq;
    stamp();
    __atomic_store_n(&out_->seq, 2 * seq_, __ATOMIC_RELEASE);
}

void UmeHandPublisher::stamp() {
    std::memcpy(out_->magic, FH_HANDS_MAGIC, 8);
    out_->version = FH_HANDS_VERSION;
    out_->size = sizeof(fh_hands_v4_t);
    std::memset(file_->src.producer, 0, sizeof(file_->src.producer));
    std::strncpy(file_->src.producer, "ft-hands-ume", sizeof(file_->src.producer) - 1);
}

void UmeHandPublisher::write(const std::vector<HandSnapshot>& hands, uint64_t capture_ns, uint64_t publish_ns,
                             const Pose& world_from_head, bool head_valid) {
    if (!file_) return;
    const size_t n = std::min<size_t>(hands.size(), FH_HANDS_MAX_HANDS);
    seq_ = std::max(seq_, __atomic_load_n(&out_->seq, __ATOMIC_ACQUIRE) / 2);
    __atomic_store_n(&out_->seq, 2 * ++seq_ - 1, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    stamp();

    if (head_valid) {
        file_->src.head_flags = FH_HEAD_VALID;
        file_->src.head_space = FH_SPACE_STANDING;
        file_->src.head_ns = capture_ns;
        put_vec3(file_->src.head_p, world_from_head.position);
        put_quat_xyzw(file_->src.head_q, world_from_head.orientation);
    } else {
        file_->src.head_flags = 0;
        file_->src.head_space = FH_SPACE_NONE;
        file_->src.head_ns = 0;
        std::memset(file_->src.head_p, 0, sizeof(file_->src.head_p));
        std::memset(file_->src.head_q, 0, sizeof(file_->src.head_q));
    }

    bool seen_side[2] = {false, false};
    uint32_t nc = 0;
    for (size_t k = 0; k < FH_HANDS_MAX_HANDS; ++k) {
        if (k >= n) {
            std::memset(&out_->hands[k], 0, sizeof(out_->hands[k]));
            std::memset(&file_->fits[k], 0, sizeof(file_->fits[k]));
            std::memset(&file_->motion[k], 0, sizeof(file_->motion[k]));
            continue;
        }
        const HandSnapshot& snap = hands[k];
        const int s = snap.hand.side == Side::Right ? 1 : 0;
        seen_side[s] = true;
        MotionState& ms = motion_[s];
        const auto mp = mediapipe::from_openxr(snap.hand);
        const Vec3 pc = palm_center(mp);
        const Quat wq = snap.hand.rot(Joint::Wrist);
        if (ms.id != snap.id || ms.prev_ns == 0 || static_cast<int64_t>(capture_ns) <= ms.prev_ns) {
            ms = MotionState{snap.id, static_cast<int64_t>(capture_ns), pc, wq, {}, {}, {}, {}};
        } else {
            const float dt = static_cast<float>(static_cast<int64_t>(capture_ns) - ms.prev_ns) * 1e-9f;
            if (dt > 1e-4f && dt < 0.25f) {
                Vec3 raw_v = (pc - ms.prev_palm) * (1.0f / dt);
                const float sp = length(raw_v);
                if (sp > 4.0f) raw_v = raw_v * (4.0f / sp);
                Vec3 raw_w = PoweredOneEuroQuat::rotvec(ms.prev_wrist, wq) * (1.0f / dt);
                const float wsp = length(raw_w);
                if (wsp > 15.0f) raw_w = raw_w * (15.0f / wsp);
                const float af = 1.0f - std::exp(-dt / 0.04f);
                const float as = dt / (dt + 1.0f / (2.0f * kPi * 1.5f));
                ms.vel_fast = ms.vel_fast + (raw_v - ms.vel_fast) * af;
                ms.angvel_fast = ms.angvel_fast + (raw_w - ms.angvel_fast) * af;
                ms.vel_slow = ms.vel_slow + (raw_v - ms.vel_slow) * as;
                ms.angvel_slow = ms.angvel_slow + (raw_w - ms.angvel_slow) * as;
            }
            ms.prev_ns = static_cast<int64_t>(capture_ns);
            ms.prev_palm = pc;
            ms.prev_wrist = wq;
        }
        fill_hand_records(snap, capture_ns, ms.vel_fast, ms.angvel_fast, ms.vel_slow, ms.angvel_slow,
                          out_->hands[k], file_->fits[k], file_->motion[k], out_->capsules, nc);
    }
    for (int s = 0; s < 2; ++s)
        if (!seen_side[s]) motion_[s] = MotionState{};
    for (uint32_t k = nc; k < FH_HANDS_MAX_CAPSULES; ++k) std::memset(&out_->capsules[k], 0, sizeof(fh_capsule_t));
    out_->capture_ns = capture_ns;
    out_->publish_ns = publish_ns;
    out_->nhands = static_cast<uint32_t>(n);
    out_->ncapsules = nc;
    __atomic_store_n(&out_->seq, 2 * seq_, __ATOMIC_RELEASE);
}

// ---------------------------------------------------------------- UmeGestureTracker

UmeGestureTracker::UmeGestureTracker(const GestureConfig& cfg) : cfg_(cfg) {
    for (int s = 0; s < 2; ++s) {
        ps_[s].detector.set_settings(cfg_.meta_pinch);
        ps2_[s].detector.set_settings(cfg_.meta_pinch);
    }
}

void UmeGestureTracker::end_slot(fh_pinch_t& slot, int side, const char* kind, int64_t t_ns, bool lost) {
    slot.flags = (slot.flags & ~uint32_t(FH_PINCH_DOWN)) | (lost ? uint32_t(FH_PINCH_LOST) : 0u);
    ++slot.ends;
    slot.end_ns = static_cast<uint64_t>(t_ns);
    events.push_back({side, kind, lost ? "lost" : "end", slot.distance});
}

void UmeGestureTracker::update(const HandSnapshot* left, const HandSnapshot* right, int64_t t_ns) {
    events.clear();
    const HandSnapshot* by_side[2] = {left, right};

    for (int s = 0; s < 2; ++s) {
        const HandSnapshot* snap = by_side[s];
        const bool tracked = snap && snap->hand.tracked;

        // ---- 1. Grip (Frametop curl-based closed-hand detector) ----
        fh_pinch_t& go = grip_[s];
        GripState& gs = gs_[s];
        const bool grip_down = (go.flags & FH_PINCH_DOWN) != 0;
        const bool pinch_holding =
            ((pinch_[s].flags & FH_PINCH_DOWN) && (t_ns - static_cast<int64_t>(pinch_[s].begin_ns)) * 1e-9 >= cfg_.grip_takeover_s) ||
            ((pinch2_[s].flags & FH_PINCH_DOWN) && (t_ns - static_cast<int64_t>(pinch2_[s].begin_ns)) * 1e-9 >= cfg_.grip_takeover_s);

        std::array<Vec3, 21> mp{};
        float curls[4] = {2.0f, 2.0f, 2.0f, 2.0f};
        bool have_curls = false;
        if (tracked) {
            mp = mediapipe::from_openxr(snap->hand);
            have_curls = finger_curls(mp, curls);
        }

        if (!tracked || !have_curls) {
            go.flags &= ~FH_PINCH_TRACKED;
            if (grip_down && (t_ns - gs.seen_ns) * 1e-9 > cfg_.grip_armed_s * 0.0 + cfg_.grace_s) {
                end_slot(go, s, "grip", t_ns, true);
                gs.follow_id = 0;
            }
        } else {
            gs.seen_ns = t_ns;
            const double mean_curl = (curls[0] + curls[1] + curls[2] + curls[3]) * 0.25;
            const double max_curl = std::max({curls[0], curls[1], curls[2], curls[3]});
            const Vec3 pc = palm_center(mp);
            const float thumb_idx = distance(mp[4], mp[8]);
            go.flags |= FH_PINCH_TRACKED;
            go.hand_id = snap->id;
            go.distance = static_cast<float>(mean_curl);
            go.strength = static_cast<float>(std::clamp((cfg_.grip_end - mean_curl) / (cfg_.grip_end - cfg_.grip_begin), 0.0, 1.0));
            put_vec3(go.point, pc);
            if (!grip_down) {
                if (mean_curl > cfg_.grip_end) gs.open_ns = t_ns;
                const bool ahead = -pc.z >= cfg_.grip_min_ahead_m &&
                                   std::atan2(-pc.y, -pc.z) / kDeg <= cfg_.grip_max_down_deg;
                if (max_curl < cfg_.grip_begin && ahead && thumb_idx >= cfg_.grip_thumb_off_m && !pinch_holding &&
                    gs.open_ns && (t_ns - gs.open_ns) * 1e-9 <= cfg_.grip_armed_s) {
                    go.flags = (go.flags | FH_PINCH_DOWN) & ~FH_PINCH_LOST;
                    ++go.begins;
                    go.begin_ns = static_cast<uint64_t>(t_ns);
                    put_vec3(go.begin_point, pc);
                    gs.follow_id = snap->id;
                    gs.open_frames = 0;
                    events.push_back({s, "grip", "begin", go.distance});
                }
            } else if (mean_curl > cfg_.grip_end) {
                if (++gs.open_frames >= cfg_.grip_end_frames) {
                    end_slot(go, s, "grip", t_ns, false);
                    gs.follow_id = 0;
                    gs.open_ns = t_ns;
                }
            } else {
                gs.open_frames = 0;
            }
        }

        const bool now_gripping = (go.flags & FH_PINCH_DOWN) != 0;
        // A grip starting within grip_takeover_s of a pinch takes over (ends the pinch as lost).
        auto check_grip_takeover = [&](fh_pinch_t& po, PinchState& ps, const char* kind) {
            if (now_gripping && (po.flags & FH_PINCH_DOWN) &&
                (t_ns - static_cast<int64_t>(po.begin_ns)) * 1e-9 < cfg_.grip_takeover_s) {
                end_slot(po, s, kind, t_ns, true);
                ps.follow_id = 0;
                ps.hybrid_on = false;
            }
        };
        check_grip_takeover(pinch_[s], ps_[s], "pinch");
        check_grip_takeover(pinch2_[s], ps2_[s], "pinch2");

        // ---- 2. Index pinch & middle pinch (MetaPinch + optional MGV32 hybrid) ----
        auto update_pinch = [&](fh_pinch_t& po, PinchState& ps, const fh_pinch_t& other_po, Joint tip, Joint other_tip,
                                int ml_start_gesture, bool require_index_ext, const char* kind) {
            const bool down = (po.flags & FH_PINCH_DOWN) != 0;
            if (!tracked) {
                po.flags &= ~FH_PINCH_TRACKED;
                ps.frames_tracked = 0;
                if (down && (t_ns - ps.seen_ns) * 1e-9 > cfg_.grace_s) {
                    end_slot(po, s, kind, t_ns, true);
                    ps.follow_id = 0;
                    ps.detector.reset();
                    ps.hybrid_on = false;
                }
                return;
            }
            ps.seen_ns = t_ns;
            ++ps.frames_tracked;

            const HandState& h = snap->hand;
            PinchResult m = ps.detector.update(h, tip);
            if (cfg_.hybrid_pinch && h.gesture_model) {
                if (h.gesture == ml_start_gesture)
                    ps.ml_start_until = t_ns + static_cast<int64_t>(cfg_.hybrid_window_ms) * 1'000'000LL;
                if (!m.click) {
                    ps.hybrid_on = false;
                } else if (!ps.hybrid_on && t_ns < ps.ml_start_until) {
                    ps.hybrid_on = true;
                    ps.ml_start_until = 0;
                }
                m.click = ps.hybrid_on;
            }

            const float bone_d = MetaPinch::bone_distance(h, tip);
            const float other_d = MetaPinch::bone_distance(h, other_tip);
            const Vec3 anchor = pinch_anchor(mp);
            po.flags |= FH_PINCH_TRACKED;
            po.hand_id = snap->id;
            po.distance = bone_d;
            po.strength = m.strength;
            put_vec3(po.point, anchor);

            const bool fist = cfg_.fist_curl > 0.0f && have_curls && curls[0] < cfg_.fist_curl && curls[1] < cfg_.fist_curl;
            const bool other_down = (other_po.flags & FH_PINCH_DOWN) != 0;
            const float margin = require_index_ext ? cfg_.middle_other_margin_m : 0.0f;
            const bool own = bone_d + margin < other_d;
            const bool ext_ok = !require_index_ext || (have_curls && curls[0] >= cfg_.middle_index_extended_min && ps.frames_tracked >= 5);

            if (!down) {
                if (!m.click) ps.held_back = false;
                if (now_gripping || other_down) {
                    // blocked by grip or other pinch
                } else if (m.click && (fist || !own || !ext_ok)) {
                    if (fist) ps.held_back = true;
                } else if (m.click && !ps.held_back) {
                    po.flags = (po.flags | FH_PINCH_DOWN) & ~FH_PINCH_LOST;
                    ++po.begins;
                    po.begin_ns = static_cast<uint64_t>(t_ns);
                    put_vec3(po.begin_point, anchor);
                    ps.follow_id = snap->id;
                    events.push_back({s, kind, "begin", bone_d});
                }
            } else if (!m.click) {
                end_slot(po, s, kind, t_ns, false);
                ps.follow_id = 0;
            }
        };

        update_pinch(pinch_[s], ps_[s], pinch2_[s], Joint::IndexTip, Joint::MiddleTip, 6, false, "pinch");
        update_pinch(pinch2_[s], ps2_[s], pinch_[s], Joint::MiddleTip, Joint::IndexTip, 9, true, "pinch2");
    }
}

void UmeGestureTracker::release(int64_t t_ns) {
    events.clear();
    for (int s = 0; s < 2; ++s) {
        pinch_[s].flags &= ~FH_PINCH_TRACKED;
        pinch2_[s].flags &= ~FH_PINCH_TRACKED;
        grip_[s].flags &= ~FH_PINCH_TRACKED;
        if (pinch_[s].flags & FH_PINCH_DOWN) end_slot(pinch_[s], s, "pinch", t_ns, true);
        if (pinch2_[s].flags & FH_PINCH_DOWN) end_slot(pinch2_[s], s, "pinch2", t_ns, true);
        if (grip_[s].flags & FH_PINCH_DOWN) end_slot(grip_[s], s, "grip", t_ns, true);
        ps_[s].detector.reset(), ps_[s].hybrid_on = false, ps_[s].follow_id = 0;
        ps2_[s].detector.reset(), ps2_[s].hybrid_on = false, ps2_[s].follow_id = 0;
        gs_[s].follow_id = 0;
    }
}

bool UmeGestureTracker::engaged() const {
    for (int s = 0; s < 2; ++s) {
        for (const fh_pinch_t& o : {pinch_[s], pinch2_[s], grip_[s]})
            if ((o.flags & FH_PINCH_DOWN) || ((o.flags & FH_PINCH_TRACKED) && o.strength > 0.3f)) return true;
    }
    return false;
}

// ---------------------------------------------------------------- UmeGesturePublisher

bool UmeGesturePublisher::open(const std::string& run_dir, const UmeGestureTracker& g, std::string& err) {
    const std::string path = run_dir + "/gestures";
    const int fd = ::open(path.c_str(), O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0 || ftruncate(fd, sizeof(fh_gestures_t)) < 0) {
        if (fd >= 0) ::close(fd);
        err = path + ": " + std::strerror(errno);
        return false;
    }
    void* m = mmap(nullptr, sizeof(fh_gestures_t), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    ::close(fd);
    if (m == MAP_FAILED) {
        err = path + ": can't map it";
        return false;
    }
    use(static_cast<fh_gestures_t*>(m), g);
    return true;
}

void UmeGesturePublisher::use(fh_gestures_t* mem, const UmeGestureTracker& g) {
    out_ = mem;
    const bool ours = !std::memcmp(out_->magic, FH_GESTURES_MAGIC, 8) && out_->version == FH_GESTURES_VERSION;
    if (!ours) std::memset(out_, 0, sizeof(*out_));
    stamp();
    seq_ = __atomic_load_n(&out_->seq, __ATOMIC_ACQUIRE) / 2 + 1;
    __atomic_store_n(&out_->seq, 2 * ++seq_ - 1, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    end_down(0);
    out_->begin_m = g.config().meta_pinch.range_mm * 0.001f * (1.0f - g.config().meta_pinch.start);
    out_->end_m = g.config().meta_pinch.range_mm * 0.001f;
    out_->grip_begin = static_cast<float>(g.config().grip_begin);
    out_->grip_end = static_cast<float>(g.config().grip_end);
    __atomic_store_n(&out_->seq, 2 * seq_, __ATOMIC_RELEASE);
}

void UmeGesturePublisher::stamp() {
    std::memcpy(out_->magic, FH_GESTURES_MAGIC, 8);
    out_->version = FH_GESTURES_VERSION;
    out_->size = sizeof(fh_gestures_t);
    std::memset(out_->producer, 0, sizeof(out_->producer));
    std::strncpy(out_->producer, "ft-hands-ume", sizeof(out_->producer) - 1);
}

void UmeGesturePublisher::end_down(uint64_t now_ns) {
    for (fh_pinch_t* slots : {out_->pinch, out_->grip, out_->pinch2})
        for (int s = 0; s < 2; ++s) {
            fh_pinch_t& o = slots[s];
            if (o.begins == o.ends) continue;
            o.ends = o.begins;
            o.end_ns = now_ns;
            o.flags = (o.flags & ~FH_PINCH_DOWN) | FH_PINCH_LOST;
        }
}

void UmeGesturePublisher::end_left_down(uint64_t now_ns) {
    if (!out_) return;
    seq_ = std::max(seq_, __atomic_load_n(&out_->seq, __ATOMIC_ACQUIRE) / 2);
    __atomic_store_n(&out_->seq, 2 * ++seq_ - 1, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    end_down(now_ns);
    __atomic_store_n(&out_->seq, 2 * seq_, __ATOMIC_RELEASE);
}

void UmeGesturePublisher::write(const UmeGestureTracker& g, uint64_t capture_ns, uint64_t publish_ns) {
    if (!out_) return;
    seq_ = std::max(seq_, __atomic_load_n(&out_->seq, __ATOMIC_ACQUIRE) / 2);
    __atomic_store_n(&out_->seq, 2 * ++seq_ - 1, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    stamp();
    for (int kind = 0; kind < 3; ++kind) {
        for (int s = 0; s < 2; ++s) {
            const fh_pinch_t& in = kind == 2 ? g.pinch2(s) : kind == 1 ? g.grip(s) : g.pinch(s);
            fh_pinch_t& o = kind == 2 ? out_->pinch2[s] : kind == 1 ? out_->grip[s] : out_->pinch[s];
            const uint32_t base_b = o.begins - last_begins_[kind][s];
            const uint32_t base_e = o.ends - last_ends_[kind][s];
            o = in;
            o.begins = base_b + in.begins;
            o.ends = base_e + in.ends;
            last_begins_[kind][s] = in.begins;
            last_ends_[kind][s] = in.ends;
        }
    }
    out_->capture_ns = capture_ns;
    out_->publish_ns = publish_ns;
    __atomic_store_n(&out_->seq, 2 * seq_, __ATOMIC_RELEASE);
}

// ---------------------------------------------------------------- Profile persistence

std::string default_profile_path() {
    const char* state = std::getenv("XDG_STATE_HOME");
    const char* home = std::getenv("HOME");
    std::string dir = (state && *state) ? std::string(state) : (std::string(home ? home : "") + "/.local/state");
    return dir + "/frametop/hands/ume-profile";
}

bool load_profile(const std::string& path, UmeHandProfile& out) {
    std::ifstream in(path);
    if (!in) return false;
    UmeHandProfile p;
    bool got_scale = false;
    std::string line;
    while (std::getline(in, line)) {
        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = line.substr(0, eq), v = line.substr(eq + 1);
        if (k == "scale") {
            p.scale = std::strtof(v.c_str(), nullptr);
            got_scale = p.scale > 0.6f && p.scale < 1.5f;
        } else if (k == "digits") {
            std::istringstream ss(v);
            float d[5] = {1, 1, 1, 1, 1};
            if (ss >> d[0] >> d[1] >> d[2] >> d[3] >> d[4]) {
                bool ok = true;
                for (float x : d) ok = ok && x >= 0.6f && x <= 1.4f;
                if (ok) p.digits = {d[0], d[1], d[2], d[3], d[4]};
            }
        } else if (k == "shape_applied") {
            p.shape_applied = (v == "1" || v == "true");
        }
    }
    if (!got_scale) return false;
    p.valid = true;
    out = p;
    return true;
}

bool save_profile(const std::string& path, const UmeHandProfile& p) {
    if (!p.valid || !(p.scale > 0.6f && p.scale < 1.5f)) return false;
    // Create parent directories best-effort.
    for (size_t pos = 1; (pos = path.find('/', pos)) != std::string::npos; ++pos) {
        mkdir(path.substr(0, pos).c_str(), 0700);
    }
    const std::string tmp = path + ".tmp";
    FILE* f = std::fopen(tmp.c_str(), "w");
    if (!f) return false;
    const int n = std::fprintf(f, "version=1\nscale=%.5f\ndigits=%.5f %.5f %.5f %.5f %.5f\nshape_applied=%d\n",
                               p.scale, p.digits[0], p.digits[1], p.digits[2], p.digits[3], p.digits[4],
                               p.shape_applied ? 1 : 0);
    if (std::fclose(f) != 0 || n <= 0 || std::rename(tmp.c_str(), path.c_str()) != 0) {
        unlink(tmp.c_str());
        return false;
    }
    return true;
}

// ---------------------------------------------------------------- Model discovery

std::string default_models_dir() {
    const char* data = std::getenv("XDG_DATA_HOME");
    const char* home = std::getenv("HOME");
    std::string base = (data && *data) ? std::string(data) : (std::string(home ? home : "") + "/.local/share");
    return base + "/frametop/hands/umeframe";
}

UmeModelLayout resolve_ume_models(const std::string& root_dir, const std::string& pref) {
    UmeModelLayout out;
    const std::string root = expand_home(root_dir.empty() ? default_models_dir() : root_dir);

    auto pick_dir = [&](const std::string& sub, const std::string& probe1, const std::string& probe2) {
        const std::string nested = root + "/" + sub;
        if (file_readable(nested + "/" + probe1) || (!probe2.empty() && file_readable(nested + "/" + probe2)))
            return nested;
        if (file_readable(root + "/" + probe1) || (!probe2.empty() && file_readable(root + "/" + probe2)))
            return root;
        return nested;
    };

    out.umetrack_dir = pick_dir("umetrack", "umetrack_hand_model.json", "hand_model.json");
    out.mediapipe_dir = pick_dir("mediapipe", "palm_detection_lite.onnx", "hand_detector.onnx");

    const bool has_mp = (file_readable(out.mediapipe_dir + "/palm_detection_lite.onnx") &&
                         file_readable(out.mediapipe_dir + "/hand_landmark_lite.onnx")) ||
                        (file_readable(out.mediapipe_dir + "/hand_detector.onnx") &&
                         file_readable(out.mediapipe_dir + "/hand_landmarks_detector.onnx"));
    if (!has_mp) {
        out.error = "MediaPipe finder models missing in " + out.mediapipe_dir +
                    " (need palm_detection_lite.onnx + hand_landmark_lite.onnx)";
        return out;
    }

    auto has_meta_int8 = [&] {
        return file_readable(out.umetrack_dir + "/hand_model.json") &&
               ((file_readable(out.umetrack_dir + "/fwdpe_enc_int8.onnx") &&
                 file_readable(out.umetrack_dir + "/fwdpe_head_1view.onnx") &&
                 file_readable(out.umetrack_dir + "/fwdpe_head_2view.onnx")) ||
                (file_readable(out.umetrack_dir + "/fwdpe_1view_int8.onnx") &&
                 file_readable(out.umetrack_dir + "/fwdpe_2view_int8.onnx")));
    };
    auto has_meta_fp = [&] {
        return file_readable(out.umetrack_dir + "/hand_model.json") &&
               ((file_readable(out.umetrack_dir + "/fwdpe_enc.onnx") &&
                 file_readable(out.umetrack_dir + "/fwdpe_head_1view.onnx") &&
                 file_readable(out.umetrack_dir + "/fwdpe_head_2view.onnx")) ||
                (file_readable(out.umetrack_dir + "/fwdpe_1view.onnx") &&
                 file_readable(out.umetrack_dir + "/fwdpe_2view.onnx")));
    };
    auto has_ume_split_int8 = [&] {
        return (file_readable(out.umetrack_dir + "/umetrack_hand_model.json") ||
                file_readable(out.umetrack_dir + "/hand_model.json")) &&
               file_readable(out.umetrack_dir + "/umetrack_enc_int8.onnx") &&
               file_readable(out.umetrack_dir + "/umetrack_head_1view.onnx") &&
               file_readable(out.umetrack_dir + "/umetrack_head_2view.onnx");
    };
    auto has_ume_split_fp = [&] {
        return (file_readable(out.umetrack_dir + "/umetrack_hand_model.json") ||
                file_readable(out.umetrack_dir + "/hand_model.json")) &&
               file_readable(out.umetrack_dir + "/umetrack_enc.onnx") &&
               file_readable(out.umetrack_dir + "/umetrack_head_1view.onnx") &&
               file_readable(out.umetrack_dir + "/umetrack_head_2view.onnx");
    };
    auto has_ume_mono_int8 = [&] {
        return (file_readable(out.umetrack_dir + "/umetrack_hand_model.json") ||
                file_readable(out.umetrack_dir + "/hand_model.json")) &&
               file_readable(out.umetrack_dir + "/umetrack_1view_int8.onnx") &&
               file_readable(out.umetrack_dir + "/umetrack_2view_int8.onnx");
    };
    auto has_ume_mono_fp = [&] {
        return (file_readable(out.umetrack_dir + "/umetrack_hand_model.json") ||
                file_readable(out.umetrack_dir + "/hand_model.json")) &&
               file_readable(out.umetrack_dir + "/umetrack_1view.onnx") &&
               file_readable(out.umetrack_dir + "/umetrack_2view.onnx");
    };

    const bool want_meta = pref == "meta" || pref == "meta_int8";
    const bool want_fp = pref == "float" || pref == "meta";
    const bool want_auto = pref.empty() || pref == "auto";

    if ((want_auto || want_meta) && !want_fp && has_meta_int8()) {
        out.model_mode = "meta_int8";
        out.split = file_readable(out.umetrack_dir + "/fwdpe_enc_int8.onnx") &&
                    file_readable(out.umetrack_dir + "/fwdpe_head_2view.onnx");
        out.ok = true;
        out.summary = out.split ? "Meta DPE int8 (split)" : "Meta DPE int8";
        return out;
    }
    if ((want_auto || want_meta) && has_meta_fp()) {
        out.model_mode = "meta";
        out.split = file_readable(out.umetrack_dir + "/fwdpe_enc.onnx") &&
                    file_readable(out.umetrack_dir + "/fwdpe_head_2view.onnx");
        out.ok = true;
        out.summary = out.split ? "Meta DPE float (split)" : "Meta DPE float";
        return out;
    }
    if (!want_meta) {
        if (!want_fp && has_ume_split_int8()) {
            out.model_mode = "int8";
            out.split = true;
            out.ok = true;
            out.summary = "UmeTrack int8 (split)";
            return out;
        }
        if (has_ume_split_fp()) {
            out.model_mode = "float";
            out.split = true;
            out.ok = true;
            out.summary = "UmeTrack float (split)";
            return out;
        }
        if (!want_fp && has_ume_mono_int8()) {
            out.model_mode = "int8";
            out.split = false;
            out.ok = true;
            out.summary = "UmeTrack int8 (monolithic)";
            return out;
        }
        if (has_ume_mono_fp()) {
            out.model_mode = "float";
            out.split = false;
            out.ok = true;
            out.summary = "UmeTrack float (monolithic)";
            return out;
        }
    }

    out.error = "No UmeTrack or Meta DPE models found in " + out.umetrack_dir +
                " (build with hands/umeframe/tools/build_umetrack_split.py)";
    return out;
}

}  // namespace fht::bridge
