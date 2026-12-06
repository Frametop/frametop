// ft-umehands: UmeFrame's hand tracking as Frametop's hands and gestures files.
//
// UmeFrame's tracker (fht-trackerd) sends each camera frame's hands (wire::Packet) to the Frame's
// own SteamVR driver, and the driver sends the head pose back (wire::HeadPose). This program sits
// between them on loopback: the tracker sends to it (handtracking.conf pc_driver_port, 27870) and
// it forwards to the driver (driver.txt port, 27875); the driver sends head poses to it (driver.txt
// head_pose_port, 27876) and it forwards them to the tracker (handtracking.conf head_pose_port,
// 27871). The PC link doesn't pass through here: the tracker sends to the PC itself.
//
// While the Frametop desktop runs (an ft-screens process) and isn't paused (run_dir/park), the
// program owns the hands: it publishes them as Frametop's hands and gestures files, and forwards
// them to UmeFrame's driver with every button, pinch, fist and microgesture cleared. SteamVR still
// shows UmeFrame's hands, but only Frametop acts on them, so a pinch clicks once. Otherwise it
// forwards the packets unchanged and publishes nothing, so games, and the SteamVR dashboard with
// Frametop closed, get UmeFrame's hands as before.
//
// Each frame's hands go into the head frame at capture time (UmeFrame sends them placed in the
// room): its joints as MediaPipe's 21 landmarks and as the skeleton, with their orientations and
// radii. The pinches and middle pinches are UmeFrame's own (the packets' pinch buttons, which its
// SteamVR laser clicked with); the pinch also begins on a bunched hand (thumb at both the index and
// middle tips), which Meta's rule misses. Fists come from Frametop's grip detector, linked from this
// tree's hands/track sources (hands/Makefile, `make umeframe`). The files are taken over from
// ft-hands as Frametop's hands/include/fh_hands.md ("Producers") describes: run_dir/held is touched
// every second while the program owns the hands.
//
//   ft-umehands [--dry-run] [--log-gestures] [--frametop-pinch]
//     --dry-run         forward everything unchanged, publish nothing (prints the same logs)
//     --log-gestures    the detectors' distances and curls, 10 times a second
//     --frametop-pinch  publish Frametop's pinch detectors instead (they need the fingers 4.5-7.6 cm
//                       apart on UmeFrame's joints to let go), and no bunched-hand pinch
// Frametop's detectors take ft-hands' settings (HANDS_PINCH_* in ~/.config/frametop.conf).

#include "../../conf/ft_conf.h"
#include "../track/io.h"
#include "../track/park.h"
#include "../track/pinch.h"
#include "../track/skeleton.h"

#include <arpa/inet.h>
#include <dirent.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace {

constexpr const char *kProducer = "umeframe";

// ------------------------------------------------------------------ UmeFrame's wire format
// Mirrors UmeFrame's include/fht/protocol.h, wire version 2 (UmeFrame by Minty245, MIT:
// https://github.com/Minty245/UmeFrame).
namespace wire {
constexpr uint32_t kMagic = 0x31544846;      // "FHT1"
constexpr uint32_t kHeadMagic = 0x48544846;  // "FHTH"
constexpr uint32_t kRoomSpace = 1u << 0;     // joints are in the room, placed with the head pose at capture
constexpr uint32_t kAhead = 1u << 2;         // a motion-model look-ahead, sent after the real frame
constexpr uint8_t kIndexPinch = 1 << 0, kMiddlePinch = 1 << 1;  // Hand::buttons: UmeFrame's pinch detector
#pragma pack(push, 1)
struct Pose {
    float px, py, pz;
    float qw, qx, qy, qz;
};
struct Joint {
    Pose pose;
    float radius;
};
struct Hand {
    uint8_t tracked, side, buttons, flags;
    float confidence;
    float pinch[4];
    float grip;
    Pose aim;
    Joint joints[26];  // OpenXR XR_EXT_hand_tracking order
    uint8_t gestures;
};
struct Packet {
    uint32_t magic;
    uint16_t version, size;
    uint32_t sequence, flags;
    int64_t timestamp_ns;  // CLOCK_MONOTONIC at capture
    Hand hands[2];         // [0] left, [1] right
};
struct HeadPose {
    uint32_t magic;
    uint16_t version, size;
    int64_t timestamp_ns;  // CLOCK_MONOTONIC when the driver read the pose
    Pose pose;             // tracking universe (the driver's: raw) from head
    uint8_t valid;
};
#pragma pack(pop)
static_assert(sizeof(Hand) == 889 && sizeof(Packet) == 1802, "UmeFrame wire layout");
}  // namespace wire

// MediaPipe's landmark k is OpenXR joint kFromXr[k]: the wrist, then each digit's joints from the
// base of its first moving bone to the tip (OpenXR's palm and finger metacarpals have no landmark).
constexpr int kFromXr[21] = {1, 2, 3, 4, 5, 7, 8, 9, 10, 12, 13, 14, 15, 17, 18, 19, 20, 22, 23, 24, 25};

// ------------------------------------------------------------------ small math
struct Quat {
    double w = 1, x = 0, y = 0, z = 0;
};
V3 vcross(const V3 &a, const V3 &b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
V3 rotate(const Quat &q, const V3 &v) {
    const V3 u{q.x, q.y, q.z};
    const V3 t = vcross(u, v) * 2.0;
    return v + t * q.w + vcross(u, t);
}
Quat conj(const Quat &q) { return {q.w, -q.x, -q.y, -q.z}; }
Quat mul(const Quat &a, const Quat &b) {
    return {a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z, a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
            a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x, a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w};
}
V3 rotvec(Quat q) {  // the rotation as axis times angle (rad)
    if (q.w < 0) q = {-q.w, -q.x, -q.y, -q.z};
    const double s = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z);
    if (s < 1e-9) return {0, 0, 0};
    const double a = 2 * std::atan2(s, q.w) / s;
    return {q.x * a, q.y * a, q.z * a};
}
Quat nlerp(Quat a, const Quat &b, double f) {
    if (a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z < 0) a = {-a.w, -a.x, -a.y, -a.z};
    Quat r{a.w + (b.w - a.w) * f, a.x + (b.x - a.x) * f, a.y + (b.y - a.y) * f, a.z + (b.z - a.z) * f};
    const double n = std::sqrt(r.w * r.w + r.x * r.x + r.y * r.y + r.z * r.z);
    return n > 0 ? Quat{r.w / n, r.x / n, r.y / n, r.z / n} : Quat{};
}

struct HeadSample {
    int64_t t = 0;
    V3 p{};
    Quat q;
};

// The driver's head poses of the last 2 s, for placing each frame's hands in the head frame at
// its capture time, as the tracker placed them in the room.
class HeadRing {
public:
    void add(const HeadSample &s) {
        if (!ring_.empty() && s.t <= ring_.back().t) return;  // a repeat
        ring_.push_back(s);
        while (ring_.size() > 1 && s.t - ring_.front().t > 2'000'000'000) ring_.pop_front();
    }
    // The pose at t, interpolated; false with none within 50 ms.
    bool at(int64_t t, HeadSample &out) const {
        constexpr int64_t kNear = 50'000'000;
        if (ring_.empty() || t < ring_.front().t - kNear || t > ring_.back().t + kNear) return false;
        if (t <= ring_.front().t) return out = ring_.front(), true;
        if (t >= ring_.back().t) return out = ring_.back(), true;
        size_t i = ring_.size() - 1;
        while (i > 0 && ring_[i - 1].t > t) --i;
        const HeadSample &a = ring_[i - 1], &b = ring_[i];
        if (b.t - a.t > 2 * kNear) return false;
        const double f = double(t - a.t) / double(b.t - a.t);
        out.t = t, out.p = a.p + (b.p - a.p) * f, out.q = nlerp(a.q, b.q, f);
        return true;
    }

private:
    std::deque<HeadSample> ring_;
};

// ------------------------------------------------------------------ the files' writers
// What ft-hands' Publisher (track/io.cpp) and GesturePublisher (track/pinch.cpp) write, with this
// program as the producer, the head pose in src, and a takeover's rules: open the existing file,
// carry seq and the gesture counters on, never truncate or replace it.

// One side's hand as UmeFrame tracks it, in the head frame at capture time. UmeFrame's tracker fits
// its own hand model (UmeTrack's), so its joints are published as the skeleton as they are: Frametop's
// skeleton fit, run on them, didn't follow them (its fingertips sat 3 cm off on average) and added a
// filter on top of UmeFrame's own.
struct Side {
    Hand h;              // for Frametop's detectors: pts = smooth = the 21 landmarks
    float radius[21]{};  // the joints' radii
    Quat q[21];          // the joints' orientations (OpenXR's convention, which Frametop's skeleton uses)
    V3 vel{}, angvel{};  // palm centre and palm turn, m/s and rad/s, followed with a 40 ms time constant
    V3 last_palm{};
    Quat last_q;
    int64_t last_t = 0;
    bool live = false;
};

// The skeleton record (include/fh_hands.h fh_hand_fit_t) from UmeFrame's joints. Its 26 joint angles
// stay zero: they are Frametop's own parameters, and none of its hand features reads them.
void fill_fit(const Side &sd, uint64_t capture_ns, fh_hand_fit_t &o) {
    std::memset(&o, 0, sizeof o);
    const Hand &h = sd.h;
    const V3 *p = h.pts;
    auto put = [](float *out, const V3 &v) {
        for (int k = 0; k < 3; ++k) out[k] = float(v[k]);
    };
    o.id = uint32_t(h.id);
    o.flags = FH_FIT_VALID | FH_FIT_SETTLED | FH_FIT_ELBOW_HEAD_UP | (h.right() ? FH_FIT_RIGHT : 0);
    o.tracked_ns = capture_ns;
    for (int i = 0; i < 21; ++i) {
        put(o.joints[i].p, p[i]);
        o.joints[i].radius = sd.radius[i];
        const Quat &q = sd.q[i];
        o.joints[i].q[0] = float(q.x), o.joints[i].q[1] = float(q.y), o.joints[i].q[2] = float(q.z),
        o.joints[i].q[3] = float(q.w);
    }
    for (int b = 0; b < 20; ++b) o.bone_len[b] = float(norm(p[b + 1] - p[b % 4 == 0 ? 0 : b]));
    // ft-hands' arm model (track/skeleton.cpp), with its forearm of 2.8 palm lengths
    put(o.elbow, skel::Skeleton::elbow(p[0], p[9], h.right() ? 1 : -1, 2.8 * norm(p[9] - p[0]), V3{0, 1, 0}));
    put(o.pinch_point, (p[5] + p[9]) * 0.5);
    put(o.contact, (p[4] + p[8]) * 0.5);
    o.pinch_d[0] = float(norm(p[4] - p[8]));
    o.pinch_d[1] = float(norm(p[4] - p[12]));
    o.settled = 1;
    put(o.vel_head, sd.vel);
    put(o.angvel_head, sd.angvel);
}

void fill_motion(const Side &sd, fh_hand_motion_t &o) {
    std::memset(&o, 0, sizeof o);
    o.id = uint32_t(sd.h.id);
    o.flags = FH_MOTION_VALID;
    for (int k = 0; k < 3; ++k) o.vel[k] = float(sd.vel[k]), o.angvel[k] = float(sd.angvel[k]);
    o.views = uint32_t(sd.h.nviews);
}
// track/io.cpp's capsules, the same shapes.
const int kThumbBones[][2] = {{0, 1}, {1, 2}, {2, 3}, {3, 4}};
const int kFingerBones[][2] = {{5, 6}, {6, 7}, {7, 8}, {9, 10}, {10, 11}, {11, 12}, {13, 14}, {14, 15}, {15, 16},
                               {17, 18}, {18, 19}, {19, 20}};
const int kPalmBones[][2] = {{0, 5}, {0, 9}, {0, 13}, {0, 17}, {5, 9}, {9, 13}, {13, 17}, {1, 5}};
constexpr double kThumbR = 0.0095, kFingerR = 0.0085, kPalmR = 0.015, kArm[2] = {0.028, 0.034}, kArmLen = 0.16,
                 kMargin = 0.004, kNearCut = 0.12;

void put_capsule(fh_capsule_t *caps, uint32_t &n, V3 a, V3 b, double ra, double rb) {
    if (n >= FH_HANDS_MAX_CAPSULES) return;
    const double za = -a[2] - kNearCut, zb = -b[2] - kNearCut;
    if (za < 0 && zb < 0) return;
    if (za < 0 || zb < 0) {
        const double t = za / (za - zb);
        const V3 m = a + (b - a) * t;
        const double rm = ra + (rb - ra) * t;
        if (za < 0) a = m, ra = rm;
        else b = m, rb = rm;
    }
    fh_capsule_t &c = caps[n++];
    for (int k = 0; k < 3; ++k) c.a[k] = float(a[k]), c.b[k] = float(b[k]);
    c.ra = float(ra + kMargin), c.rb = float(rb + kMargin);
}

// Maps run_dir/NAME at least `size` bytes long, creating it if needed; grows a shorter one.
void *map_file(const char *name, size_t size, std::string &err) {
    const std::string path = run_dir() + "/" + name;
    const int fd = ::open(path.c_str(), O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
    struct stat st;
    if (fd < 0 || fstat(fd, &st) != 0 || (size_t(st.st_size) < size && ftruncate(fd, off_t(size)) != 0)) {
        err = path + ": " + std::strerror(errno);
        if (fd >= 0) close(fd);
        return nullptr;
    }
    void *m = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (m == MAP_FAILED) return err = path + ": can't map it", nullptr;
    return m;
}

uint64_t odd_begin(volatile uint64_t &seq, uint64_t &mine) {
    mine = std::max(mine, seq / 2);  // past another producer's publishes
    __atomic_store_n(&seq, 2 * ++mine - 1, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    return mine;
}
void even_end(volatile uint64_t &seq, uint64_t mine) { __atomic_store_n(&seq, 2 * mine, __ATOMIC_RELEASE); }

class HandsWriter {
public:
    bool open(std::string &err) {
        f_ = static_cast<fh_hands_v4_t *>(map_file("hands", sizeof(fh_hands_v4_t), err));
        return f_ != nullptr;
    }
    uint64_t seq() const { return __atomic_load_n(&f_->v1.seq, __ATOMIC_ACQUIRE); }
    void write(const std::vector<const Side *> &in, uint64_t capture_ns, const HeadSample *head) {
        std::vector<const Side *> hands = in;
        std::sort(hands.begin(), hands.end(), [](const Side *a, const Side *b) { return a->h.frames > b->h.frames; });
        if (hands.size() > FH_HANDS_MAX_HANDS) hands.resize(FH_HANDS_MAX_HANDS);
        fh_hands_t &o = f_->v1;
        odd_begin(o.seq, seq_);
        std::memcpy(o.magic, FH_HANDS_MAGIC, 8);
        o.version = FH_HANDS_VERSION;
        o.size = sizeof(fh_hands_v4_t);
        std::memset(o.reserved, 0, sizeof o.reserved);
        uint32_t nc = 0;
        for (size_t k = 0; k < FH_HANDS_MAX_HANDS; ++k) {
            fh_hand_t &oh = o.hands[k];
            std::memset(&oh, 0, sizeof oh);
            if (k >= hands.size()) continue;
            const Hand &h = hands[k]->h;
            const V3 *pts = h.pts;
            oh.id = uint32_t(h.id);
            oh.flags = (h.right() ? FH_HAND_RIGHT : 0) | (h.nviews >= 2 ? FH_HAND_STEREO : 0);
            oh.confidence = float(std::min(1.0, h.frames / 5.0));
            for (int i = 0; i < 21; ++i)
                for (int j = 0; j < 3; ++j) oh.pts[i][j] = float(pts[i][j]);
            const uint32_t first = nc;
            for (auto &b : kThumbBones) put_capsule(o.capsules, nc, pts[b[0]], pts[b[1]], kThumbR, kThumbR);
            for (auto &b : kFingerBones) put_capsule(o.capsules, nc, pts[b[0]], pts[b[1]], kFingerR, kFingerR);
            for (auto &b : kPalmBones) put_capsule(o.capsules, nc, pts[b[0]], pts[b[1]], kPalmR, kPalmR);
            const V3 wrist = pts[0], d = wrist - pts[9];
            const double n = norm(d);
            if (n > 0.02) put_capsule(o.capsules, nc, wrist, wrist + d * (kArmLen / n), kArm[0], kArm[1]);
            oh.ncapsules = nc - first;
        }
        for (uint32_t k = nc; k < FH_HANDS_MAX_CAPSULES; ++k) std::memset(&o.capsules[k], 0, sizeof(fh_capsule_t));
        for (size_t k = 0; k < FH_HANDS_MAX_HANDS; ++k) {
            if (k < hands.size()) {
                fill_fit(*hands[k], capture_ns, f_->fits[k]);
                fill_motion(*hands[k], f_->motion[k]);
            } else {
                std::memset(&f_->fits[k], 0, sizeof f_->fits[k]);
                std::memset(&f_->motion[k], 0, sizeof f_->motion[k]);
            }
        }
        fh_hands_src_t &src = f_->src;
        std::memset(&src, 0, sizeof src);
        std::strncpy(src.producer, kProducer, sizeof src.producer - 1);
        if (head) {
            src.head_flags = FH_HEAD_VALID;
            src.head_space = FH_SPACE_RAW;
            src.head_ns = uint64_t(head->t);
            for (int k = 0; k < 3; ++k) src.head_p[k] = float(head->p[k]);
            src.head_q[0] = float(head->q.x), src.head_q[1] = float(head->q.y), src.head_q[2] = float(head->q.z),
            src.head_q[3] = float(head->q.w);
        }
        o.capture_ns = capture_ns;
        o.publish_ns = mono_ns();
        o.nhands = uint32_t(hands.size());
        o.ncapsules = nc;
        even_end(o.seq, seq_);
    }

private:
    fh_hands_v4_t *f_ = nullptr;
    uint64_t seq_ = 0;
};

// What the gestures file holds: per kind (0 pinch, 1 grip, 2 middle pinch) and side (0 left, 1 right),
// and the thresholds in use.
struct GestureSlots {
    const fh_pinch_t *g[3][2];
    double begin_m, end_m, grip_begin, grip_end;
};

class GesturesWriter {
public:
    // Ends, as lost, any gesture the previous producer left down, and stamps the thresholds. The
    // detectors' gestures so far (none down: the caller released them) stay out of the file.
    bool open(const GestureSlots &in, std::string &err) {
        if (!f_) f_ = static_cast<fh_gestures_t *>(map_file("gestures", sizeof(fh_gestures_t), err));
        if (!f_) return false;
        const bool known = !std::memcmp(f_->magic, FH_GESTURES_MAGIC, 8) && f_->version == FH_GESTURES_VERSION;
        odd_begin(f_->seq, seq_);
        if (!known) {
            const uint64_t s = f_->seq;
            std::memset(f_, 0, sizeof *f_);
            f_->seq = s;
        }
        stamp();
        end_down();
        f_->begin_m = float(in.begin_m);
        f_->end_m = float(in.end_m);
        f_->grip_begin = float(in.grip_begin);
        f_->grip_end = float(in.grip_end);
        even_end(f_->seq, seq_);
        for (int g = 0; g < 3; ++g)
            for (int s = 0; s < 2; ++s) last_b_[g][s] = in.g[g][s]->begins, last_e_[g][s] = in.g[g][s]->ends;
        return true;
    }
    void write(const GestureSlots &in, uint64_t capture_ns) {
        odd_begin(f_->seq, seq_);
        stamp();
        for (int g = 0; g < 3; ++g)
            for (int s = 0; s < 2; ++s) {
                const fh_pinch_t &from = *in.g[g][s];
                fh_pinch_t &o = g == 2 ? f_->pinch2[s] : g ? f_->grip[s] : f_->pinch[s];
                // the counters carry on from the file's (the detectors' own start at 0)
                const uint32_t base_b = o.begins - last_b_[g][s], base_e = o.ends - last_e_[g][s];
                o = from;
                o.begins = base_b + from.begins, o.ends = base_e + from.ends;
                last_b_[g][s] = from.begins, last_e_[g][s] = from.ends;
            }
        f_->capture_ns = capture_ns;
        f_->publish_ns = mono_ns();
        even_end(f_->seq, seq_);
    }

private:
    void stamp() {
        std::memcpy(f_->magic, FH_GESTURES_MAGIC, 8);
        f_->version = FH_GESTURES_VERSION;
        f_->size = sizeof(fh_gestures_t);
        std::memset(f_->producer, 0, sizeof f_->producer);
        std::strncpy(f_->producer, kProducer, sizeof f_->producer - 1);
    }
    void end_down() {
        for (fh_pinch_t *slots : {f_->pinch, f_->grip, f_->pinch2})
            for (int s = 0; s < 2; ++s) {
                fh_pinch_t &o = slots[s];
                if (o.begins == o.ends) continue;
                o.ends = o.begins;
                o.end_ns = mono_ns();
                o.flags = (o.flags & ~FH_PINCH_DOWN) | FH_PINCH_LOST;
            }
    }
    fh_gestures_t *f_ = nullptr;
    uint64_t seq_ = 0;
    uint32_t last_b_[3][2] = {}, last_e_[3][2] = {};
};

// A pinch as UmeFrame's own detector calls it (the packet's button bit: Meta's pinch rule, on at about
// 14 mm between the thumb's and the finger's last bones, off past 20 mm), in the gestures file's terms.
// It's the detector UmeFrame's SteamVR laser clicked with. Frametop's (track/pinch.cpp) is tuned for
// MediaPipe's landmarks: on UmeFrame's joints it began at 1.3-2.0 cm between the tips and ended only at
// 4.5-7.6 cm, so a drag held on until the fingers opened wide.
//
// Bunched hand (the index pinch only; Frametop's card grab and three-finger pinch use it): Meta's rule
// doesn't fire when the thumb touches the index and middle tips together (headset test: thumb-index
// 0.3-0.6 cm, thumb-middle 0.9-1.2 cm, UmeFrame's pinch strength 0.08-0.09, no button). While UmeFrame's
// button is up, a pinch begins when the thumb tip is within kBunchBegin of both tips and holds until
// either tip is more than kBunchEnd away. UmeFrame's button, whenever it is down, is the source: it takes
// over from a bunched pinch, and a bunched hand takes over from it, with no end or begin between.
class ButtonPinch {
public:
    // other_tip: the finger whose tip must also be at the thumb for a bunched pinch (-1: none).
    ButtonPinch(uint8_t bit, int tip, int other_tip = -1) : bit_(bit), tip_(tip), other_(other_tip) {}
    // Each frame, per side: its hand (null: not tracked), the packet's buttons, and whether the hand
    // grips (no pinch begins on a fist; one already down carries on).
    void update(int s, const Hand *h, uint8_t buttons, bool gripping, int64_t t) {
        fh_pinch_t &o = side_[s];
        const bool down = o.flags & FH_PINCH_DOWN;
        if (!h) {
            o.flags &= ~FH_PINCH_TRACKED;
            if (down && t - seen_[s] > 250'000'000) end(s, t, true);  // ft-hands' grace
            return;
        }
        if (down && o.hand_id != uint32_t(h->id)) end(s, t, true);
        seen_[s] = t;
        const V3 point = (h->pts[0] + h->pts[5] + h->pts[9] + h->pts[13] + h->pts[17]) * 0.2;  // palm centre
        const double d = norm(h->pts[4] - h->pts[tip_]);
        o.flags |= FH_PINCH_TRACKED;
        o.hand_id = uint32_t(h->id);
        o.distance = float(d);
        o.strength = float(std::clamp((kEnd - d) / (kEnd - kBegin), 0.0, 1.0));
        for (int k = 0; k < 3; ++k) o.point[k] = float(point[k]);
        const bool want = buttons & bit_;
        const double d2 = other_ >= 0 ? norm(h->pts[4] - h->pts[other_]) : 1e9;
        const bool tight = d <= kBunchBegin && d2 <= kBunchBegin;
        if (!(o.flags & FH_PINCH_DOWN)) {
            if ((want || tight) && !gripping) {
                o.flags = (o.flags | FH_PINCH_DOWN) & ~FH_PINCH_LOST;
                ++o.begins, o.begin_ns = uint64_t(t);
                for (int k = 0; k < 3; ++k) o.begin_point[k] = o.point[k];
                bunched_[s] = !want;
                events.push_back({s, want ? "begin" : "begin (bunched)", t, d, point});
            }
        } else if (bunched_[s]) {
            if (want) bunched_[s] = false;
            else if (d > kBunchEnd || d2 > kBunchEnd) end(s, t, false);
        } else if (!want) {
            if (tight) bunched_[s] = true;
            else end(s, t, false);
        }
    }
    void release(int64_t t) {
        for (int s = 0; s < 2; ++s)
            if (side_[s].flags & FH_PINCH_DOWN) end(s, t, true);
    }
    const fh_pinch_t &side(int s) const { return side_[s]; }
    bool bunched(int s) const { return bunched_[s] && (side_[s].flags & FH_PINCH_DOWN); }
    // The hands it has been down on for at least `s` seconds (Grip::update's `blocked`).
    std::vector<int> holding(int64_t t, double secs) const {
        std::vector<int> ids;
        for (const fh_pinch_t &o : side_)
            if ((o.flags & FH_PINCH_DOWN) && (t - int64_t(o.begin_ns)) / 1e9 >= secs) ids.push_back(int(o.hand_id));
        return ids;
    }
    std::vector<Pinch::Event> events;  // this frame's, for the log
    // The thresholds the file states, as tip distances: where UmeFrame's rule switches on and off is
    // about here on its joints. The pointer helper rewinds a pinching ray to where the tips were kEnd apart.
    static constexpr double kBegin = 0.02, kEnd = 0.035;
    // Bunched hand: begins within 1.5 cm of both tips (pointing hands never came under 3.3 cm); holds until
    // a tip is past 3 cm, under Frametop's 3.5 cm release and over the 1.5-1.6 cm of the test's bunched
    // frames, so a loose hold doesn't flicker and an opening hand lets go within a frame or two.
    static constexpr double kBunchBegin = 0.015, kBunchEnd = 0.03;

private:
    void end(int s, int64_t t, bool lost) {
        fh_pinch_t &o = side_[s];
        const bool b = bunched_[s];
        bunched_[s] = false;
        o.flags = (o.flags & ~FH_PINCH_DOWN) | (lost ? FH_PINCH_LOST : 0);
        ++o.ends, o.end_ns = uint64_t(t);
        events.push_back({s, lost ? (b ? "lost (bunched)" : "lost") : (b ? "end (bunched)" : "end"), t, o.distance,
                          {o.point[0], o.point[1], o.point[2]}});
    }
    uint8_t bit_;
    int tip_, other_;
    fh_pinch_t side_[2]{};
    bool bunched_[2] = {false, false};
    int64_t seen_[2] = {0, 0};
};

// ------------------------------------------------------------------ settings
std::map<std::string, std::string> read_kv(const std::string &path) {  // UmeFrame's "key = value" files
    std::map<std::string, std::string> kv;
    std::ifstream in(path);
    std::string line;
    auto trim = [](std::string s) {
        const size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
        return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
    };
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        const size_t eq = line.find('=');
        if (eq != std::string::npos) kv[trim(line.substr(0, eq))] = trim(line.substr(eq + 1));
    }
    return kv;
}
int kv_int(const std::map<std::string, std::string> &kv, const char *key, int def) {
    auto it = kv.find(key);
    return it == kv.end() || it->second.empty() ? def : std::atoi(it->second.c_str());
}

// ft-hands' number settings (track/main.cpp setting_number): unset or not a number leaves v.
void conf_number(const char *key, double &v, double lo, double hi) {
    const std::string t = ft_conf::Setting(key, "");
    double x;
    if (!t.empty() && ft_conf_number(t.c_str(), &x)) v = std::clamp(x, lo, hi);
}

// ------------------------------------------------------------------ loopback UDP
// A non-blocking socket bound to 127.0.0.1:port; -1 if the port is taken.
int udp_bound(uint16_t port, std::string &err) {
    const int fd = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) return err = std::string("socket: ") + std::strerror(errno), -1;
    sockaddr_in a{};
    a.sin_family = AF_INET, a.sin_port = htons(port), a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(fd, reinterpret_cast<sockaddr *>(&a), sizeof a) != 0) {
        err = "127.0.0.1:" + std::to_string(port) + ": " + std::strerror(errno);
        close(fd);
        return -1;
    }
    return fd;
}
void send_local(int fd, uint16_t port, const void *data, size_t len) {
    sockaddr_in a{};
    a.sin_family = AF_INET, a.sin_port = htons(port), a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sendto(fd, data, len, MSG_DONTWAIT, reinterpret_cast<sockaddr *>(&a), sizeof a);
}

// SteamVR keeps the hands' poses and skeletons, but no button, pinch, fist or microgesture.
void mask_inputs(wire::Packet &p) {
    for (wire::Hand &h : p.hands) {
        h.buttons = 0, h.gestures = 0, h.grip = 0;
        for (float &v : h.pinch) v = 0;
    }
}

// A process named `comm` runs (/proc/PID/comm; Frametop's ft-screens runs in its container, which
// shares the host's process table).
bool process_running(const char *comm) {
    DIR *d = opendir("/proc");
    if (!d) return false;
    const size_t want = std::strlen(comm);
    bool found = false;
    char path[300], name[32];
    while (dirent *e = readdir(d)) {
        if (e->d_name[0] < '1' || e->d_name[0] > '9') continue;
        std::snprintf(path, sizeof path, "/proc/%s/comm", e->d_name);
        const int fd = ::open(path, O_RDONLY | O_CLOEXEC);
        if (fd < 0) continue;
        const ssize_t n = ::read(fd, name, sizeof name);
        close(fd);
        if (n == ssize_t(want + 1) && !std::memcmp(name, comm, want)) {
            found = true;
            break;
        }
    }
    closedir(d);
    return found;
}

volatile std::sig_atomic_t g_stop = 0;
void on_signal(int) { g_stop = 1; }

void touch_held(const std::string &path) {
    const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) return;
    const std::string body = std::string(kProducer) + " (ft-umehands)\n";
    if (::write(fd, body.data(), body.size()) < 0) {
    }
    close(fd);
}

}  // namespace

int main(int argc, char **argv) {
    bool dry = false, log_gestures = false, ft_pinch = false;
    int ports_arg[4] = {0, 0, 0, 0};
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--dry-run") dry = true;
        else if (a == "--log-gestures") log_gestures = true;
        else if (a == "--frametop-pinch") ft_pinch = true;
        else if (a == "--ports" && i + 1 < argc &&
                 std::sscanf(argv[++i], "%d,%d,%d,%d", &ports_arg[0], &ports_arg[1], &ports_arg[2], &ports_arg[3]) == 4) {
        } else {
            std::fprintf(stderr,
                         "usage: %s [--dry-run] [--log-gestures] [--frametop-pinch]\n"
                         "          [--ports LISTEN,DRIVER,DRIVER_HEAD,TRACKER_HEAD] (tests: instead of UmeFrame's)\n",
                         argv[0]);
            return 2;
        }
    }
    std::signal(SIGINT, on_signal);
    std::signal(SIGTERM, on_signal);
    setvbuf(stdout, nullptr, _IOLBF, 0);

    // The four ports, from UmeFrame's two config files.
    const char *home = std::getenv("HOME");
    const std::string cfg_dir = std::string(home ? home : "") + "/.config/frame-hand-tracking/";
    const std::string ume_conf = cfg_dir + "handtracking.conf", driver_conf = cfg_dir + "driver.txt";
    const auto ume = read_kv(ume_conf), drv = read_kv(driver_conf);
    const uint16_t listen_port = uint16_t(ports_arg[0] ? ports_arg[0] : kv_int(ume, "pc_driver_port", 27870));
    const uint16_t driver_port = uint16_t(ports_arg[1] ? ports_arg[1] : kv_int(drv, "port", 27870));
    const uint16_t driver_head_port = uint16_t(ports_arg[2] ? ports_arg[2] : kv_int(drv, "head_pose_port", 27871));
    const uint16_t tracker_head_port = uint16_t(ports_arg[3] ? ports_arg[3] : kv_int(ume, "head_pose_port", 27871));
    int64_t head_offset_ns = int64_t(kv_int(ume, "head_time_offset_ms", 0)) * 1'000'000;
    if (driver_port == listen_port || driver_head_port == tracker_head_port) {
        std::fprintf(stderr,
                     "UmeFrame's tracker and driver use the same ports (hands %u, head poses %u), so nothing passes "
                     "through here. Set port = 27875 and head_pose_port = 27876 in %s (hands/umeframe/install.sh "
                     "does) and restart SteamVR.\n",
                     driver_port, driver_head_port, driver_conf.c_str());
        return 3;
    }
    if (!ume.empty() && kv_int(ume, "local_driver", 1) == 0)
        std::printf("UmeFrame's local_driver is 0: its tracker sends no hands to this Frame\n");

    std::string err;
    const int head_rx = udp_bound(driver_head_port, err);
    if (head_rx < 0) {
        std::fprintf(stderr, "head poses from UmeFrame's driver: %s\n", err.c_str());
        return 1;
    }
    int hand_rx = -1;
    const int tx = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (tx < 0) {
        std::perror("socket");
        return 1;
    }

    // ft-hands' detectors and settings (track/main.cpp).
    PinchParams pinch_params;
    pinch_params.dip = ft_conf::Setting("HANDS_PINCH_DIP", "") == "1";
    conf_number("HANDS_PINCH_FIST_CURL", pinch_params.fist_curl, -1e9, 1e9);
    conf_number("HANDS_PINCH_END", pinch_params.end_m, 0.025, 0.08);
    conf_number("HANDS_PINCH_DRAG_OPEN", pinch_params.drag_open_m, 0.03, 0.12);
    conf_number("HANDS_PINCH_DRAG_OPEN_S", pinch_params.drag_open_s, 0.0, 1.0);
    conf_number("HANDS_GRIP_TAKEOVER_S", pinch_params.grip_takeover_s, 0.0, 1.0);
    conf_number("HANDS_PINCH_EARLY", pinch_params.early.lead_s, 0.0, 0.1);
    PinchParams middle_params = pinch_params;
    middle_params.finger = 12, middle_params.other_finger = 8, middle_params.other_margin = 0.01;
    middle_params.extended_finger = 8, middle_params.min_frames = 5;
    middle_params.dip = false;
    middle_params.early.lead_s = 0;
    pinch_params.other_finger = 12;
    Pinch pinch(pinch_params), middle(middle_params);
    Grip grip{GripParams{}};
    ButtonPinch ume_pinch(wire::kIndexPinch, 8, ft_pinch ? -1 : 12), ume_middle(wire::kMiddlePinch, 12);
    // What goes into the gestures file: UmeFrame's pinches (or Frametop's with --frametop-pinch) and
    // Frametop's grip.
    auto slots = [&] {
        GestureSlots o;
        for (int s = 0; s < 2; ++s) {
            o.g[0][s] = ft_pinch ? &pinch.side(s) : &ume_pinch.side(s);
            o.g[1][s] = &grip.side(s);
            o.g[2][s] = ft_pinch ? &middle.side(s) : &ume_middle.side(s);
        }
        o.begin_m = ft_pinch ? pinch.params().begin_m : ButtonPinch::kBegin;
        o.end_m = ft_pinch ? pinch.params().end_m : ButtonPinch::kEnd;
        o.grip_begin = grip.params().begin, o.grip_end = grip.params().end;
        return o;
    };
    auto release_gestures = [&](int64_t t) {
        pinch.release(t), middle.release(t), grip.release(t), ume_pinch.release(t), ume_middle.release(t);
    };

    const std::string dir = run_dir();
    const std::string held_path = dir + "/held", park_path = dir + "/park", needed_path = dir + "/needed";
    HandsWriter hands_out;
    GesturesWriter gestures_out;
    if (!dry && !hands_out.open(err)) {
        std::fprintf(stderr, "%s\n", err.c_str());
        return 1;
    }

    // Owning the hands: idle -> taking (held touched, waiting for ft-hands to park) -> publishing
    // (the files are ours, and SteamVR gets the hands without inputs). Back to idle when UmeFrame
    // stops sending, the Frametop desktop closes, or Frametop pauses (run_dir/park).
    enum class State { idle, taking, publishing } state = State::idle;
    uint64_t t_house = 0, t_second = 0, t_bind = 0, t_held = 0, t_taking = 0, taking_seq = 0, t_last_packet = 0;
    uint64_t t_status = mono_ns(), t_glog = 0;
    time_t conf_mtime = 0;
    bool parked = false, desktop = false, said_waiting = false, said_bind = false;
    Side sides[2];
    // ids no earlier ft-hands run is likely to have handed out
    int next_id = 1'000'000 + int(mono_ns() / 1'000'000 % 1'000'000) * 100;
    HeadRing heads;
    // for the status line
    unsigned n_packets = 0, n_frames = 0, n_nohead = 0, n_pub = 0, n_heads = 0, n_tracked[2] = {0, 0};
    double lat_sum = 0;

    std::printf("ft-umehands: UmeFrame's hands 127.0.0.1:%u -> driver :%u, head poses :%u -> tracker :%u%s\n",
                listen_port, driver_port, driver_head_port, tracker_head_port,
                dry ? " (dry run: forwarding unchanged, publishing nothing)" : "");

    auto release = [&](uint64_t now) {  // every gesture down ends, as lost, and the hands go
        release_gestures(int64_t(now));
        for (Side &s : sides) s.live = false;
        if (state == State::publishing) {
            hands_out.write({}, now, nullptr);
            gestures_out.write(slots(), now);
        }
    };

    // One of the tracker's frames: into the head frame, then the detectors and the files.
    auto process = [&](const wire::Packet &p) {
        ++n_frames;
        const int64_t t = p.timestamp_ns;
        HeadSample head;
        const bool room = p.flags & wire::kRoomSpace;
        if (room && !heads.at(t + head_offset_ns, head)) {
            ++n_nohead;
            return;
        }
        std::vector<const Hand *> live;
        std::vector<const Side *> live_sides;
        const Quat head_inv = conj(head.q);
        for (int s = 0; s < 2; ++s) {
            const wire::Hand &w = p.hands[s];
            Side &sd = sides[s];
            if (!w.tracked) {
                sd.live = false;
                continue;
            }
            ++n_tracked[s];
            if (!sd.live) sd = Side{}, sd.h.id = next_id++, sd.live = true;
            Hand &h = sd.h;
            for (int i = 0; i < 21; ++i) {
                const wire::Joint &j = w.joints[kFromXr[i]];
                const V3 r{j.pose.px, j.pose.py, j.pose.pz};
                const Quat q{j.pose.qw, j.pose.qx, j.pose.qy, j.pose.qz};
                h.pts[i] = room ? rotate(head_inv, r - head.p) : r;
                h.smooth[i] = h.pts[i];
                h.res_pt[i] = 0;
                sd.q[i] = room ? mul(head_inv, q) : q;
                sd.radius[i] = j.radius;
            }
            h.has_pts = true;
            h.residual = 0, h.nviews = 2, h.right_score = s, h.side = s, h.scale = 1;
            h.seen_ns = t, ++h.frames;
            // the palm's motion, followed as ft-hands does (40 ms)
            const V3 palm = (h.pts[0] + h.pts[5] + h.pts[9] + h.pts[13] + h.pts[17]) * 0.2;
            if (sd.last_t && t > sd.last_t && t - sd.last_t < 300'000'000) {
                const double dt = (t - sd.last_t) / 1e9, a = 1 - std::exp(-dt / 0.04);
                const V3 v = (palm - sd.last_palm) * (1 / dt), wv = rotvec(mul(sd.q[0], conj(sd.last_q))) * (1 / dt);
                sd.vel = sd.vel + (v - sd.vel) * a, sd.angvel = sd.angvel + (wv - sd.angvel) * a;
            }
            sd.last_palm = palm, sd.last_q = sd.q[0], sd.last_t = t;
            live.push_back(&h);
            live_sides.push_back(&sd);
        }

        // ft-hands' gesture order (track/main.cpp): no grip begins on a hand holding a pinch
        const double takeover = pinch_params.grip_takeover_s;
        std::vector<int> holding = ft_pinch ? pinch.holding(t) : ume_pinch.holding(t, takeover);
        const std::vector<int> held2 = ft_pinch ? middle.holding(t) : ume_middle.holding(t, takeover);
        holding.insert(holding.end(), held2.begin(), held2.end());
        grip.update(live, {}, t, holding);
        const std::vector<int> gripping = grip.gripping();
        // Frametop's pinch detectors run either way: published with --frametop-pinch, else only logged
        pinch.update(live, {}, t, gripping, middle.down());
        middle.update(live, {}, t, gripping, pinch.down());
        ume_pinch.events.clear(), ume_middle.events.clear();
        for (int s = 0; s < 2; ++s) {
            const Hand *h = sides[s].live ? &sides[s].h : nullptr;
            const bool fist = h && std::find(gripping.begin(), gripping.end(), h->id) != gripping.end();
            ume_pinch.update(s, h, p.hands[s].buttons, fist, t);
            ume_middle.update(s, h, p.hands[s].buttons, fist, t);
        }

        if (state == State::publishing) {
            hands_out.write(live_sides, uint64_t(t), room ? &head : nullptr);
            gestures_out.write(slots(), uint64_t(t));
            ++n_pub, lat_sum += (mono_ns() - uint64_t(t)) / 1e6;
        }
        const std::pair<const char *, const std::vector<Pinch::Event> *> logs[] = {
            {"pinch", ft_pinch ? &pinch.events : &ume_pinch.events},
            {"middle", ft_pinch ? &middle.events : &ume_middle.events},
            {"grip", &grip.events}};
        for (const auto &[what, ev] : logs)
            for (const Pinch::Event &x : *ev)
                std::printf("%-6s %s %-5s %s %.3f at %+.3f %+.3f %+.3f\n", what, x.side ? "right" : "left ", x.what,
                            what[0] == 'g' ? "curl" : "d", x.distance, x.point[0], x.point[1], x.point[2]);
        if (log_gestures && uint64_t(t) - t_glog >= 100'000'000) {
            t_glog = uint64_t(t);
            const GestureSlots g = slots();
            for (int k = 0; k < 2; ++k)
                if (pinch.tri_d[k] >= 0)
                    std::printf("gesture %s d %.3f middle %.3f curl %.2f umeframe pinch %.2f middle %.2f%s\n",
                                k ? "right" : "left ", pinch.tri_d[k], pinch.other_d[k], grip.curl[k],
                                p.hands[k].pinch[0], p.hands[k].pinch[1],
                                g.g[0][k]->flags & FH_PINCH_DOWN   ? (!ft_pinch && ume_pinch.bunched(k) ? " PINCH (bunched)" : " PINCH")
                                : g.g[2][k]->flags & FH_PINCH_DOWN ? " MIDDLE"
                                : g.g[1][k]->flags & FH_PINCH_DOWN ? " GRIP"
                                                                   : "");
        }
    };

    std::vector<uint8_t> buf(65536);
    while (!g_stop) {
        pollfd pfd[2] = {{head_rx, POLLIN, 0}, {hand_rx, POLLIN, 0}};
        if (poll(pfd, hand_rx >= 0 ? 2 : 1, 250) < 0 && errno != EINTR) {
            std::perror("poll");
            break;
        }
        const uint64_t now = mono_ns();

        // the driver's head poses: on to the tracker, and into the ring
        for (ssize_t n; (n = recv(head_rx, buf.data(), buf.size(), 0)) > 0;) {
            send_local(tx, tracker_head_port, buf.data(), size_t(n));
            wire::HeadPose hp;
            if (size_t(n) < sizeof hp) continue;
            std::memcpy(&hp, buf.data(), sizeof hp);
            if (hp.magic != wire::kHeadMagic || !hp.valid) continue;
            ++n_heads;
            heads.add({hp.timestamp_ns, V3{hp.pose.px, hp.pose.py, hp.pose.pz},
                       Quat{hp.pose.qw, hp.pose.qx, hp.pose.qy, hp.pose.qz}});
        }
        // the tracker's hands: on to the driver (inputs cleared while Frametop owns them), and
        // into Frametop's files
        for (ssize_t n; hand_rx >= 0 && (n = recv(hand_rx, buf.data(), buf.size(), 0)) > 0;) {
            wire::Packet p;
            if (size_t(n) != sizeof p) {
                send_local(tx, driver_port, buf.data(), size_t(n));
                continue;
            }
            std::memcpy(&p, buf.data(), sizeof p);
            if (p.magic != wire::kMagic || p.size != sizeof p) {
                send_local(tx, driver_port, buf.data(), size_t(n));
                continue;
            }
            if (state == State::publishing) {
                wire::Packet q = p;
                mask_inputs(q);
                send_local(tx, driver_port, &q, sizeof q);
            } else {
                send_local(tx, driver_port, buf.data(), size_t(n));
            }
            ++n_packets, t_last_packet = now;
            if (!(p.flags & wire::kAhead) && state != State::idle) process(p);
        }

        if (now - t_house < 250'000'000) continue;
        t_house = now;
        // The hand port, once UmeFrame's driver has let go of it (SteamVR restarted after
        // driver.txt changed): until then the driver gets the hands straight from the tracker.
        if (hand_rx < 0 && now - t_bind >= 1'000'000'000) {
            t_bind = now;
            hand_rx = udp_bound(listen_port, err);
            if (hand_rx >= 0) {
                std::printf("relaying UmeFrame's hands from 127.0.0.1:%u to its driver on :%u\n", listen_port, driver_port);
            } else if (!said_bind) {
                std::printf("%s: UmeFrame's driver still listens there (restart SteamVR to apply driver.txt's "
                            "port = %u); retrying every second\n",
                            err.c_str(), driver_port);
                said_bind = true;
            }
        }
        if (now - t_second >= 1'000'000'000) {
            t_second = now;
            const bool up = process_running("ft-screens");
            if (up != desktop) std::printf(up ? "Frametop desktop up\n" : "Frametop desktop down\n");
            desktop = up;
            struct stat st;
            if (stat(ume_conf.c_str(), &st) == 0 && st.st_mtime != conf_mtime) {  // applies live, as in UmeFrame
                conf_mtime = st.st_mtime;
                head_offset_ns = int64_t(kv_int(read_kv(ume_conf), "head_time_offset_ms", 0)) * 1'000'000;
            }
        }
        struct stat st;
        const bool want_park = stat(park_path.c_str(), &st) == 0 && !file_fresh(needed_path);
        if (want_park != parked) std::printf(want_park ? "Frametop paused (run_dir/park)\n" : "Frametop unpaused\n");
        parked = want_park;
        const bool alive = t_last_packet && now - t_last_packet < 1'000'000'000;
        const bool own = !dry && alive && desktop && !parked;

        if (own && state == State::idle) {
            touch_held(held_path), t_held = now;
            state = State::taking, t_taking = now, taking_seq = hands_out.seq(), said_waiting = false;
        } else if (own && state == State::taking && now - t_taking >= 600'000'000) {
            const uint64_t s = hands_out.seq();
            if (s == taking_seq && !(s & 1)) {
                release_gestures(int64_t(now));
                if (!gestures_out.open(slots(), err)) {
                    std::fprintf(stderr, "%s\n", err.c_str());
                    break;
                }
                state = State::publishing;
                std::printf("Frametop owns the hands: publishing them, SteamVR gets them without inputs\n");
            } else {
                if (!said_waiting) std::printf("ft-hands still publishes (recording?): waiting until it parks\n");
                said_waiting = true;
                taking_seq = s, t_taking = now - 350'000'000;  // look again in 250 ms
            }
        } else if (!own && state != State::idle) {
            const bool was = state == State::publishing;
            release(now);
            unlink(held_path.c_str());
            state = State::idle;
            if (was)
                std::printf("hands back to SteamVR with their inputs (%s)\n",
                            !alive ? "UmeFrame stopped sending" : !desktop ? "desktop down" : "Frametop paused");
        }
        if (state != State::idle && now - t_held >= 1'000'000'000) touch_held(held_path), t_held = now;

        if (now - t_status >= 10'000'000'000ull) {
            const double secs = (now - t_status) / 1e9;
            if (n_packets || state != State::idle)
                std::printf("%.0f s: %u packets relayed, %u head poses; %s: %u frames processed (%u without a head "
                            "pose), left %.0f%% right %.0f%%, published %u, capture to publish %.1f ms; pinches %u/%u "
                            "middle %u/%u grips %u/%u (left/right, begun)\n",
                            secs, n_packets, n_heads,
                            state == State::publishing ? "Frametop owns the hands"
                            : state == State::taking   ? "taking the hands over"
                                                       : "SteamVR has the hands",
                            n_frames, n_nohead, n_frames ? 100.0 * n_tracked[0] / n_frames : 0.0,
                            n_frames ? 100.0 * n_tracked[1] / n_frames : 0.0, n_pub, n_pub ? lat_sum / n_pub : 0.0,
                            slots().g[0][0]->begins, slots().g[0][1]->begins, slots().g[2][0]->begins,
                            slots().g[2][1]->begins, grip.side(0).begins, grip.side(1).begins);
            t_status = now, n_packets = n_frames = n_nohead = n_pub = n_heads = n_tracked[0] = n_tracked[1] = 0;
            lat_sum = 0;
        }
    }

    if (state != State::idle) {
        release(mono_ns());
        unlink(held_path.c_str());
    }
    std::printf("ft-umehands: stopped\n");
    return 0;
}
