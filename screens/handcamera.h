// The camera hands (HANDS_VIEW_MODEL=camera): your real hands, from the headset's own tracking
// cameras, drawn where the tracked hand is. ft-handview's GPU part is in handview.cpp and its shaders
// in handcamerashader.h; this is what it needs from the cameras: ft-camd's ring (hands/camd/fhring.h),
// which ring camera is which calibrated one, how well a camera sees a hand and which of its rows
// the hand takes, and the room -> camera transform for the head pose the hand was seen with.
// handcamerafeed.h takes the frames a hand is drawn from.
//
// How the picture is made: the hand's surface (handmesh::Build, from the tracked skeleton, a little
// fatter: Reach) is drawn for each eye. To sample the picture, step back by that extra
// thickness along the eye ray. The point goes into the head's frame as it was at capture time,
// then through the camera's fisheye (Kannala-Brandt) calibration into its image. So the picture is
// the camera's own, reprojected at the hand's real depth for each eye. Its edge is two things. The
// IR light makes the hand much brighter than a room a metre behind it, so pixels much darker than the
// palm are cut away (Params::key), and the hand's own outline shows. That can't work with something
// as near as the hand behind it. Trace compares the two sides of each edge
// in this image, keeping the soft tracked outline (Params::grow, Params::soft)
// where the samples are ambiguous. The forearm fades along its own axis.
//
// In colour: with the Arcturus colour module's cameras in ft-camd's ring (its two passthrough
// cameras, while they run), a hand one of them sees is drawn from their pictures instead
// (Params::colour; ColourPair, Ring::ReadColour). Those are Y and Cb,Cr planes (FH_FMT_NV12), made
// RGB in the shader (Params::matrix, Params::tv). The colour cameras aren't lit by the headset's IR,
// so the key starts with the tracking frames. Where the colours of the hand and its surroundings
// separate, the Cb,Cr samples from this exposure refine the outline (handcamerachroma.h).
// Without a tracking frame only the soft edge applies.
// They aren't exposed together with the tracking cameras either, and their capture times are on
// another clock, so a hand's colour frame is the one dequeued nearest its tracking frame
// (Params::lagMs moves that): typically half a frame or less (8 ms at 60 Hz) off the hand's
// place, which shows as the picture sliding on a fast hand. A hand the colour cameras don't see
// (they look ahead, 145 degrees), or have no frame for, is drawn from the tracking cameras as before;
// one across their picture's edge turns grey there, gradually (handcamerashader.h).
//
// No GPU or SteamVR calls here (tests/handview_test.cpp).
#pragma once

#include "handcut.h"
#include "../hands/camd/fhring.h"
#include "../hands/track/calib.h"

#include <json/json.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace handcamera {

using handcut::Mat;

// Live camera hands and fit samples share a pixel grid. At 43 cm across,
// including the forearm, a 16 mm finger spans about 19 texels.
constexpr int kCameraEyePx = 512;

// How the camera hands look; the live commands (handview.cpp's `camera ...`) change them.
struct Params {
    bool tight = true;      // follow camera edges, otherwise protect a fixed margin around tracked fingers
    float margin = 0.0015f; // m beyond the tracked surface before the forgiving profile fades
    float grow = 0.005f;    // m past the tracked hand the picture reaches
    float soft = 0.006f;    // ...fading out over the last this much (handcamerashader.h); 0: the surface's own hard edge
    bool arm = true;       // add the tapered forearm when there is room in front of the lens
    float wrist[2] = {0.005f, 0.03f};   // the wrist's end: fading out from [0] to [1] m behind the wrist joint
    bool key = true;        // cut away what's much darker than the palm
    float keyLo = 0.5f, keyHi = 0.72f;   // ... the key ramps from lo to hi times the palm's brightness
    float keySpread = 3;    // radius (px) to check for hand around a dark spot in the colour picture's IR key
    float solid = 0.004f;   // m inside the tracked hand's surface where the key never cuts (< 0: off, keyed all over)
    float gain = 0;         // brightness: 0 auto (the palm lifted to `bright`), else this
    float bright = 0.44f;
    float tint[3] = {1.0f, 0.95f, 0.9f};   // the grey picture times this
    // The colour cameras' pictures (the Arcturus module's), when they have the hand:
    bool colour = false;    // draw from them (HANDS_VIEW_COLOR, on unless 0: handview.cpp sets it)
    int matrix = 601;       // their Y, Cb, Cr are BT.601's or BT.709's
    bool tv = false;        // ...in the TV range (16 to 235) rather than the whole
    float colourGain = 1;   // their brightness
    float lagMs = 0;        // a colour frame is dequeued this much later than a tracking frame taken with it
    // With Room View on the room's picture shows the real hands, so a hand is drawn only where a panel is
    // behind it (handbacking.h); true: over the room too, on top of the real one.
    bool room = false;
    bool trace = true;      // follow local camera edges around the tracked surface
    bool matchRoom = true;  // use Room View's projection over panels with a calibrated colour pair
    // Move the picture along with the hand every display frame between camera frames (handglide.h;
    // HANDS_VIEW_CAMERA_GLIDE, on unless 0).
    bool glide = true;
};

// What the shader makes RGB from Y, Cb, Cr with (handcamerashader.h): range = Y's offset, Y's scale,
// Cb,Cr's scale; k = R from Cr, G from Cb, G from Cr, B from Cb.
inline void YuvToRgb(const Params &p, float range[3], float k[4]) {
    range[0] = p.tv ? 16 / 255.f : 0, range[1] = p.tv ? 255 / 219.f : 1, range[2] = p.tv ? 255 / 224.f : 1;
    const float kr = p.matrix == 709 ? 0.2126f : 0.299f, kb = p.matrix == 709 ? 0.0722f : 0.114f, kg = 1 - kr - kb;
    k[0] = 2 * (1 - kr), k[1] = -2 * (1 - kb) * kb / kg, k[2] = -2 * (1 - kr) * kr / kg, k[3] = 2 * (1 - kb);
}

// The tight profile keeps the original outer reach. A forgiving margin
// sets the inner edge of the fade, independent of the tight setting.
inline float Grow(const Params &p) { return p.tight ? p.grow : p.margin + p.soft; }

// Where the picture is still whole: this far past the tracked hand (m), the fade taking the rest out to
// Grow(p). Under the tracked surface when the fade is longer than the reach (4 mm at most: the thinnest
// finger keeps a body).
inline float Core(const Params &p) { return std::max(Grow(p) - p.soft, -0.004f); }

// Extra image for sampling both sides of a boundary. Keep the original
// fade as a fallback wherever the exposure shows no clear edge.
inline bool Resolve(const Params &p) { return p.trace && p.key && p.soft > 0 && Grow(p) > 0; }
inline bool Trace(const Params &p) { return p.tight && Resolve(p); }
inline float Reach(const Params &p) { return Trace(p) ? std::max(p.grow, .010f) : Grow(p); }

inline std::string RunDir() { return "/run/user/" + std::to_string(getuid()) + "/frametop-hands"; }

// ft-camd's ring of camera frames, read only.
class Ring {
public:
    Ring() = default;
    Ring(const Ring &) = delete;
    Ring &operator=(const Ring &) = delete;
    ~Ring() { Close(); }
    // (Re)maps the ring when it's new or ft-camd made a new one. `path`: the ring's file.
    bool Check(const std::string &path = RunDir() + "/cam-ring", bool *remapped = nullptr) {
        if (remapped) *remapped = false;
        struct stat st;
        if (stat(path.c_str(), &st) != 0) return Close(), false;
        if (base_ && st.st_ino == ino_ && size_t(st.st_size) == size_) return true;
        Close();
        const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0) return false;
        void *p = mmap(nullptr, size_t(st.st_size), PROT_READ, MAP_SHARED, fd, 0);
        close(fd);
        if (p == MAP_FAILED) return false;
        base_ = static_cast<const uint8_t *>(p), size_ = size_t(st.st_size), ino_ = st.st_ino;
        if (size_ < sizeof(fh_ring_hdr_t) || std::memcmp(hdr()->magic, FH_RING_MAGIC, 8) != 0 || hdr()->version != FH_RING_VERSION)
            return Close(), false;
        if (remapped) *remapped = true;
        return true;
    }
    void Close() {
        if (base_) munmap(const_cast<uint8_t *>(base_), size_);
        base_ = nullptr, size_ = 0, ino_ = 0;
    }
    bool ok() const { return base_; }
    const fh_ring_hdr_t *hdr() const { return reinterpret_cast<const fh_ring_hdr_t *>(base_); }
    int Find(const std::string &name) const {
        if (!base_) return -1;
        for (uint32_t i = 0; i < hdr()->ncams && i < FH_RING_MAX_CAMS; ++i)
            if (name == hdr()->cams[i].name) return int(i);
        return -1;
    }
    // Camera i's frame taken nearest monoNs (CLOCK_MONOTONIC; rawOff = RAW - MONOTONIC), within
    // 12 ms: rows y0..y1 copied into out (full width; none when out is null), its capture time
    // (MONOTONIC) in *at and, if asked, when XRService dequeued it in *dequeued.
    bool Read(int i, int64_t monoNs, int64_t rawOff, int y0, int y1, std::vector<uint8_t> *out, int64_t *at,
              int64_t *dequeued = nullptr) const {
        const fh_ring_cam_t &c = hdr()->cams[i];
        if (!Holds(c, c.height)) return false;
        const uint64_t best = Nearest(c, monoNs + rawOff, 12'000'000, &fh_ring_slot_t::capture_ns);
        if (!best) return false;
        const fh_ring_slot_t *s = Slot(c, best);
        const int64_t t = int64_t(s->capture_ns) - rawOff, dq = int64_t(s->dqbuf_ns);
        if (out) {
            const uint8_t *px = reinterpret_cast<const uint8_t *>(s) + sizeof(fh_ring_slot_t);
            out->resize(size_t(y1 - y0) * c.stride);
            std::memcpy(out->data(), px + size_t(y0) * c.stride, out->size());
        }
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (s->seq != 2 * best + 2) return false;   // torn: written over while it was copied
        *at = t;
        if (dequeued) *dequeued = dq;
        return true;
    }
    // Colour camera i's frame (FH_FMT_NV12) dequeued nearest dequeuedNs (CLOCK_MONOTONIC), within
    // `within` ns: its Y rows y0..y1 (both even) copied into out, then the Cb,Cr rows y0/2..y1/2 that go
    // with them, each `stride` bytes; when it was dequeued in *at.
    bool ReadColour(int i, int64_t dequeuedNs, int y0, int y1, std::vector<uint8_t> &out, int64_t *at,
                    int64_t within = 25'000'000) const {
        const fh_ring_cam_t &c = hdr()->cams[i];
        if (c.format != FH_FMT_NV12 || !Holds(c, c.height + c.height / 2) || y0 < 0 || y1 > int(c.height) || y0 >= y1 || (y0 | y1) & 1)
            return false;
        const uint64_t best = Nearest(c, dequeuedNs, within, &fh_ring_slot_t::dqbuf_ns);
        if (!best) return false;
        const fh_ring_slot_t *s = Slot(c, best);
        const int64_t dq = int64_t(s->dqbuf_ns);
        const uint8_t *px = reinterpret_cast<const uint8_t *>(s) + sizeof(fh_ring_slot_t);
        const size_t y = size_t(y1 - y0) * c.stride, uv = size_t(y1 - y0) / 2 * c.stride;
        out.resize(y + uv);
        std::memcpy(out.data(), px + size_t(y0) * c.stride, y);
        std::memcpy(out.data() + y, px + (size_t(c.height) + y0 / 2) * c.stride, uv);
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (s->seq != 2 * best + 2) return false;   // torn: written over while it was copied
        *at = dq;
        return true;
    }

private:
    // Successive bright tracking frames can be only 11.1 ms apart.
    // Check all completed candidates in the window before copying one.
    // Colour has a separate capture clock, so compare its dequeue times.
    uint64_t Nearest(const fh_ring_cam_t &c, int64_t target, int64_t within, uint64_t fh_ring_slot_t::*stamp) const {
        const uint64_t latest = c.latest;
        uint64_t best = 0;
        for (uint64_t n = latest; n && latest - n < c.nslots; --n) {
            const fh_ring_slot_t *s = Slot(c, n);
            if (__atomic_load_n(&s->seq, __ATOMIC_ACQUIRE) != 2 * n + 2) continue;
            const int64_t delta = std::llabs(int64_t(s->*stamp) - target);
            if (delta > within) continue;
            best = n;
            if (!delta) break;
            within = delta - 1;   // on a tie keep the newer frame
        }
        return best;
    }
    const fh_ring_slot_t *Slot(const fh_ring_cam_t &c, uint64_t n) const {
        return reinterpret_cast<const fh_ring_slot_t *>(base_ + c.slot_offset + (n % c.nslots) * c.slot_bytes);
    }
    // c's slots are inside the file, each with `rows` rows of its stride.
    bool Holds(const fh_ring_cam_t &c, size_t rows) const {
        return c.nslots && c.slot_bytes >= sizeof(fh_ring_slot_t) + rows * c.stride && c.slot_offset <= size_ &&
               c.nslots * c.slot_bytes <= size_ - c.slot_offset;
    }
    const uint8_t *base_ = nullptr;
    size_t size_ = 0;
    ino_t ino_ = 0;
};

// Which ring camera carries each calibrated one (slam_left -> its ring name), from ft-hands'
// sides.json (`json`: its text): its cameras, slam_left's and slam_right's exchanged when it says
// names_swapped. Empty when it doesn't read.
inline std::map<std::string, std::string> RingNames(const std::string &json) {
    std::map<std::string, std::string> out;
    Json::Value v;
    Json::CharReaderBuilder b;
    std::string e;
    std::unique_ptr<Json::CharReader> r(b.newCharReader());
    if (!r->parse(json.data(), json.data() + json.size(), &v, &e) || !v.isObject()) return out;
    const Json::Value &cams = v["cameras"]["cameras"];
    if (!cams.isObject()) return out;
    for (const std::string &name : cams.getMemberNames())
        if (cams[name]["ring"].isString()) out[name] = cams[name]["ring"].asString();
    if (v["names_swapped"].asBool() && out.count("slam_left") && out.count("slam_right")) std::swap(out["slam_left"], out["slam_right"]);
    return out;
}

// The ring's two colour cameras (the Arcturus module's, FH_CAM_COLOR as FH_FMT_NV12): which is the
// wearer's left and which the right, as camrec's recordings name them (the one on sensor ...001a
// is the left; failing that, the lower video node). False unless there are exactly two of one size.
//   One alone counts too, with the other -1: ft-camd leaves out a colour camera whose buffers it
// can't map (camd.c's setup_camera), and the hands then stayed black and white with the colour
// switch on (a 2026-12-09 report: video3 in the ring, video0 left out). Its side is its sensor's
// (...001a the left, else the right); both eyes draw from it.
inline bool ColourPair(const fh_ring_hdr_t *h, int *left, int *right) {
    int found[2] = {-1, -1}, n = 0;
    for (uint32_t i = 0; i < h->ncams && i < FH_RING_MAX_CAMS; ++i) {
        const fh_ring_cam_t &c = h->cams[i];
        if (!(c.flags & FH_CAM_COLOR) || c.format != FH_FMT_NV12 || !c.width || !c.height) continue;
        if (n < 2) found[n] = int(i);
        ++n;
    }
    auto is1a = [](const fh_ring_cam_t &c) { return std::string(c.sensor, strnlen(c.sensor, sizeof c.sensor)).find("001a") != std::string::npos; };
    if (n == 1) {
        const fh_ring_cam_t &a = h->cams[found[0]];
        if (a.width % 2 || a.height % 2) return false;
        *left = is1a(a) ? found[0] : -1, *right = is1a(a) ? -1 : found[0];
        return true;
    }
    if (n != 2) return false;
    const fh_ring_cam_t &a = h->cams[found[0]], &b = h->cams[found[1]];
    if (a.width != b.width || a.height != b.height || a.width % 2 || a.height % 2) return false;
    const bool aLeft = is1a(a) != is1a(b) ? is1a(a) : a.node < b.node;
    *left = found[aLeft ? 0 : 1], *right = found[aLeft ? 1 : 0];
    return true;
}

inline std::string ReadFile(const std::string &path) {
    std::ifstream f(path);
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

// Room -> camera frame (+z out of the lens), GL column-major 4x4: camera <- head (its
// calibration) <- room (`head`: the head's pose when the frame was taken).
inline void RoomToCamera(const Camera &c, const Mat &head, float out[16]) {
    double hi[3][4];   // head^-1 (rigid): R^T, -R^T t
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) hi[i][j] = head.m[j][i];
        hi[i][3] = -(head.m[0][i] * head.m[0][3] + head.m[1][i] * head.m[1][3] + head.m[2][i] * head.m[2][3]);
    }
    double ch[3][4];   // camera <- head: Rc^T (p - o)
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) ch[i][j] = c.R[j][i];
        ch[i][3] = -(c.R[0][i] * c.origin[0] + c.R[1][i] * c.origin[1] + c.R[2][i] * c.origin[2]);
    }
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 3; ++row)
            out[col * 4 + row] =
                float(ch[row][0] * hi[0][col] + ch[row][1] * hi[1][col] + ch[row][2] * hi[2][col] + (col == 3 ? ch[row][3] : 0));
        out[col * 4 + 3] = col == 3 ? 1.f : 0.f;
    }
}

// A room point in the head's frame (`head`: its pose).
inline V3 RoomToHead(const Mat &head, const float p[3]) {
    const double d[3] = {p[0] - head.m[0][3], p[1] - head.m[1][3], p[2] - head.m[2][3]};
    return {head.m[0][0] * d[0] + head.m[1][0] * d[1] + head.m[2][0] * d[2], head.m[0][1] * d[0] + head.m[1][1] * d[1] + head.m[2][1] * d[2],
            head.m[0][2] * d[0] + head.m[1][2] * d[1] + head.m[2][2] * d[2]};
}

// A calibrated camera and its ring camera (-1: not in the ring).
struct Cam {
    std::string name;   // slam_left, slam_right, upper_left, upper_right; passthrough_left, passthrough_right
    Camera cal;
    int ring = -1;
    double usable = 0;  // radius (px) of the image circle the picture is taken within
    bool colour = false;   // one of the colour module's: its frames are Y and Cb,Cr planes
};

// A room point in c's picture (`head`: the head's pose when it was taken), and how many pixels a
// metre across the view is there.
struct Spot {
    double x = 0, y = 0, perM = 0;
    bool ok = false;   // in front of the lens
};
inline Spot See(const Cam &c, const Mat &head, const float p[3]) {
    Spot s;
    const V3 hp = RoomToHead(head, p);
    double depth = 0;
    const V2 uv = c.cal.project(hp, &depth);
    if (depth <= 0.02) return s;
    const double d[3] = {hp[0] - c.cal.origin[0], hp[1] - c.cal.origin[1], hp[2] - c.cal.origin[2]};
    s.x = uv[0], s.y = uv[1], s.ok = true;
    s.perM = c.cal.fy / std::max(0.05, std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
    return s;
}
inline bool Usable(const Cam &c, const Spot &s) { return s.ok && std::hypot(s.x - c.cal.cx, s.y - c.cal.cy) <= c.usable; }

// How well `c` sees the hand (bigger is better; < 0: it doesn't): at least `least` of its 21 points
// inside the image circle, less for the palm away from the middle. Rows *y0..*y1 hold what's drawn
// of it (what to copy from the ring): the surface reaches `reach` m past each point's own radius,
// and `back` m more behind the wrist. Only those rows are this frame's, so what's drawn must stay
// inside them: a fixed margin of rows didn't cover a hand near the lens, and its edge showed an
// older frame's pixels while it moved.
inline double Score(const Cam &c, const handcut::Hand &h, const Mat &head, float reach, float back, int *y0, int *y1, int least = 15, const float *end = nullptr) {
    int inside = 0;
    double lo = 1e9, hi = -1e9, palmOff = 90;
    for (int j = 0; j < 21; ++j) {
        const Spot s = See(c, head, h.p[j]);
        if (!Usable(c, s)) continue;
        ++inside;
        // the palm's slab is 26 mm to a side at the wrist; its other pieces 12 mm thick. Half as much
        // again: toward the picture's edge the fisheye spreads a length over more pixels than perM
        const double r = j == 0 ? 0.026 + back : std::max(h.radius[j], 0.012f);
        const double pad = std::min(1.5 * (r + reach) * s.perM + 3, 400.0);
        lo = std::min(lo, s.y - pad), hi = std::max(hi, s.y + pad);
        if (j == 9) palmOff = c.cal.off_axis({s.x, s.y});
    }
    if (inside < least) return -1;
    // The arm can enter the lens circle with either end outside it.
    // Include it without changing which cameras win for the fingers.
    if (end) {
        const double armScale = std::clamp(norm(RoomToHead(head, h.p[9]) - RoomToHead(head, h.p[0])) / .0815, .7, 1.4);
        for (float t : {0.f, 0.5f, 1.f}) {
            float p[3];
            for (int i = 0; i < 3; ++i) p[i] = h.p[0][i] + t * (end[i] - h.p[0][i]);
            const Spot s = See(c, head, p);
            if (!s.ok) continue;
            // Include the measured forearm, its lateral drift and the edge probes.
            const double pad = 1.5 * (0.068 * armScale + reach) * s.perM + 3;
            lo = std::min(lo, s.y - pad), hi = std::max(hi, s.y + pad);
        }
    }
    *y0 = std::clamp(int(std::floor(lo)), 0, c.cal.height), *y1 = std::clamp(int(std::ceil(hi)) + 1, 0, c.cal.height);
    if (*y1 <= *y0) return -1;
    return std::max(0.0, inside - palmOff / 10);
}

// The palm's brightness (0..1) in rows y0.. of c's frame (`rows`, full width): a patch's mean
// round the middle of the palm (between the wrist and the middle knuckle).
inline float PalmBrightness(const Cam &c, const handcut::Hand &h, const Mat &head, const std::vector<uint8_t> &rows, int y0) {
    float mid[3];
    for (int i = 0; i < 3; ++i) mid[i] = (h.p[0][i] + h.p[9][i]) / 2;
    double depth;
    const V2 uv = c.cal.project(RoomToHead(head, mid), &depth);
    const int w = c.cal.width, n = w > 0 ? int(rows.size()) / w : 0;
    long sum = 0, cnt = 0;
    for (int y = int(uv[1]) - 10; y <= int(uv[1]) + 10; y += 2)
        for (int x = int(uv[0]) - 10; x <= int(uv[0]) + 10; x += 2) {
            const int r = y - y0;
            if (r < 0 || r >= n || x < 0 || x >= w) continue;
            sum += rows[size_t(r) * w + x], ++cnt;
        }
    return cnt ? float(sum) / cnt / 255.f : 0.5f;
}

// The gain that lifts the palm to `p.bright`, or p.gain when it's set.
inline float Gain(const Params &p, float palm) { return p.gain > 0 ? p.gain : std::clamp(p.bright / std::max(palm, 0.02f), 0.6f, 4.f); }

// The live command `camera <what> ...` (handview.cpp): true when it read, and p changed.
inline bool Command(const char *s, Params &p) {
    float a = 0, b = 0, c = 0;
    char word[16];
    if (!std::strcmp(s, "tight on") || !std::strcmp(s, "tight off")) return p.tight = !std::strcmp(s, "tight on"), true;
    if (std::sscanf(s, "margin %f", &a) == 1 && std::isfinite(a)) return p.margin = std::clamp(a, 0.f, 5.f) / 1000, true;
    if (std::sscanf(s, "grow %f", &a) == 1) return p.grow = std::clamp(a, 0.f, 30.f) / 1000, true;
    if (std::sscanf(s, "soft %f", &a) == 1) return p.soft = std::clamp(a, 0.f, 30.f) / 1000, true;
    if (!std::strcmp(s, "arm on")) return p.arm = true, true;
    if (!std::strcmp(s, "arm off")) return p.arm = false, true;
    if (std::sscanf(s, "wrist %f %f", &a, &b) == 2)
        return p.arm = false, p.wrist[0] = std::clamp(a, -50.f, 100.f) / 1000, p.wrist[1] = std::clamp(b / 1000, p.wrist[0] + 0.002f, 0.11f), true;
    if (!std::strcmp(s, "key off")) return p.key = false, true;
    if (!std::strcmp(s, "solid off")) return p.solid = -1, true;
    if (std::sscanf(s, "solid %f", &a) == 1) return p.solid = std::clamp(a, 0.f, 15.f) / 1000, true;
    if (std::sscanf(s, "key spread %f", &a) == 1) return p.keySpread = std::clamp(a, 0.f, 12.f), true;
    if (std::sscanf(s, "key %f %f", &a, &b) == 2) return p.key = true, p.keyLo = std::clamp(a, 0.f, 2.f), p.keyHi = std::max(b, p.keyLo + 0.01f), true;
    if (std::sscanf(s, "gain %15s", word) == 1 && !std::strcmp(word, "auto")) return p.gain = 0, true;
    if (std::sscanf(s, "gain %f", &a) == 1) return p.gain = std::clamp(a, 0.1f, 8.f), true;
    if (std::sscanf(s, "bright %f", &a) == 1) return p.bright = std::clamp(a, 0.05f, 1.f), true;
    if (std::sscanf(s, "tint %f %f %f", &a, &b, &c) == 3)
        return p.tint[0] = std::clamp(a, 0.f, 2.f), p.tint[1] = std::clamp(b, 0.f, 2.f), p.tint[2] = std::clamp(c, 0.f, 2.f), true;
    // the colour cameras' pictures
    if (!std::strcmp(s, "colour on") || !std::strcmp(s, "colour off")) return p.colour = s[8] == 'n', true;
    int m = 0;
    if (std::sscanf(s, "yuv %d %15s", &m, word) == 2 && (m == 601 || m == 709) && (!std::strcmp(word, "full") || !std::strcmp(word, "tv")))
        return p.matrix = m, p.tv = word[0] == 't', true;
    if (std::sscanf(s, "cgain %f", &a) == 1) return p.colourGain = std::clamp(a, 0.1f, 8.f), true;
    if (std::sscanf(s, "lag %f", &a) == 1) return p.lagMs = std::clamp(a, -50.f, 50.f), true;
    if (!std::strcmp(s, "trace on") || !std::strcmp(s, "trace off")) return p.trace = !std::strcmp(s, "trace on"), true;
    if (!std::strcmp(s, "match on") || !std::strcmp(s, "match off")) return p.matchRoom = !std::strcmp(s, "match on"), true;
    if (!std::strcmp(s, "room on") || !std::strcmp(s, "room off")) return p.room = s[6] == 'n', true;
    if (!std::strcmp(s, "glide on") || !std::strcmp(s, "glide off")) return p.glide = s[7] == 'n', true;
    return false;
}

struct ChromaKey {
    std::array<float, 4> line{};   // Cb, Cr weights, bias, confidence (0: IR alone)
    float luma = 0;                // darker of the two sample medians
    float arm = 0;                 // fraction of forearm samples resembling the hand
};

// What the GPU part takes for one camera a hand is drawn from (handview.cpp, Gpu::DrawCamera).
struct Use {
    bool ok = false;
    bool colour = false;   // a colour camera's: tex holds its Y, tex2 its Cb,Cr at half the size
    unsigned tex = 0;      // its texture (a GLuint)
    unsigned tex2 = 0;
    float to[16] = {};   // room -> camera (handcamera::RoomToCamera), GL order
    float f[4] = {}, k[4] = {}, s[4] = {};
    float rows[2] = {};  // the rows of it that are this frame's: [0] up to [1]
    float gain = 1, palm = 0.5f;
    float armLight = 0;  // measured IR level on the forearm, zero without reliable edges
    ChromaKey edge;
    int camera = -1;    // source index in Feed::cams, for fit recordings
    int64_t dequeuedNs = 0;   // identifies repeated pictures from this camera
    int64_t dequeueDeltaNs = 0;   // colour minus tracking dequeue, not exposure time
    float vivid = 1;     // a colour picture's colour: 0 grey up to 1 all of it (Feed::Vivid)
};
// A hand's Uses: [0] and [1] the cameras its picture comes from; with a colour picture, [2] and [3]
// the tracking cameras it's keyed by (their frame is the one the hand's pose was found in, and the
// IR lights the hand and not the room: the colour cameras' pictures have no such cue). Their picture
// is also the hand's where it's past the colour picture's edge.
constexpr int kUses = 4;

}  // namespace handcamera
