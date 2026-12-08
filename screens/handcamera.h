// The camera hands (HANDS_VIEW_MODEL=camera): your real hands, from the headset's own tracking
// cameras, drawn where the tracked hand is. ft-handview's GPU part is in handview.cpp and its shaders
// in handcamerashader.h; this is what it needs from the cameras: ft-camd's ring (hands/camd/fhring.h),
// which ring camera is which calibrated one, which two cameras see a hand best, the room -> camera
// transform for the head pose the hand was seen with, and the frames it draws from (Feed).
//
// How the picture is made: the hand's surface (handmesh::Build, from the tracked skeleton, a little
// fatter: Params::grow) is drawn for each eye, and each point of it takes its colour from the camera
// frame that skeleton came from: the point goes into the head's frame as it was at capture time,
// then through the camera's fisheye (Kannala-Brandt) calibration into its image. So the picture is
// the camera's own, reprojected at the hand's real depth for each eye. Its edge: the IR light makes
// the hand much brighter than the room behind it, so pixels much darker than the palm are cut away
// (Params::key), and the hand's own outline shows rather than a band of room round it.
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

// How the camera hands look; the live commands (handview.cpp's `camera ...`) change them.
struct Params {
    float grow = 0.016f;    // m the surface is drawn past the tracked hand: the key decides the outline
    float edge = 0.06f;     // how far in from the silhouette the soft edge reaches (by facing, 0..1)
    bool key = true;        // cut away what's much darker than the palm
    float keyLo = 0.5f, keyHi = 0.72f;   // ... the key ramps from lo to hi times the palm's brightness
    float gain = 0;         // brightness: 0 auto (the palm lifted to `bright`), else this
    float bright = 0.62f;
    float tint[3] = {1.0f, 0.95f, 0.9f};   // the grey picture times this
};

inline std::string RunDir() { return "/run/user/" + std::to_string(getuid()) + "/frametop-hands"; }

// ft-camd's ring of camera frames, read only.
class Ring {
public:
    Ring() = default;
    Ring(const Ring &) = delete;
    Ring &operator=(const Ring &) = delete;
    ~Ring() { Close(); }
    // (Re)maps the ring when it's new or ft-camd made a new one. `path`: the ring's file.
    bool Check(const std::string &path = RunDir() + "/cam-ring") {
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
    // 12 ms: rows y0..y1 copied into out (full width), its capture time (MONOTONIC) in *at.
    bool Read(int i, int64_t monoNs, int64_t rawOff, int y0, int y1, std::vector<uint8_t> &out, int64_t *at) const {
        const fh_ring_cam_t &c = hdr()->cams[i];
        const uint64_t latest = c.latest;
        if (!latest) return false;
        for (uint64_t n = latest; n + c.nslots > latest && n > 0; --n) {
            const auto *s = reinterpret_cast<const fh_ring_slot_t *>(base_ + c.slot_offset + (n % c.nslots) * c.slot_bytes);
            const uint64_t seq = s->seq;
            if (seq != 2 * n + 2) continue;
            const int64_t t = int64_t(s->capture_ns) - rawOff;
            if (std::llabs(t - monoNs) > 12'000'000) {
                if (t < monoNs) return false;   // older ones only get further away
                continue;
            }
            const uint8_t *px = reinterpret_cast<const uint8_t *>(s) + sizeof(fh_ring_slot_t);
            out.resize(size_t(y1 - y0) * c.stride);
            std::memcpy(out.data(), px + size_t(y0) * c.stride, out.size());
            __atomic_thread_fence(__ATOMIC_ACQUIRE);
            if (s->seq != seq) return false;   // torn: written over while it was copied
            *at = t;
            return true;
        }
        return false;
    }

private:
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
    std::string name;   // slam_left, slam_right, upper_left, upper_right
    Camera cal;
    int ring = -1;
    double usable = 0;  // radius (px) of the image circle the picture is taken within
};

// How well `c` sees the hand (bigger is better; < 0: it doesn't): at least 15 of its 21 points
// inside the image circle, less for the palm away from the middle. Rows *y0..*y1 cover the points,
// with a margin (what to copy from the ring).
inline double Score(const Cam &c, const handcut::Hand &h, const Mat &head, int *y0, int *y1) {
    int inside = 0;
    double lo = 1e9, hi = -1e9, palmOff = 90;
    for (int j = 0; j < 21; ++j) {
        double depth;
        const V2 uv = c.cal.project(RoomToHead(head, h.p[j]), &depth);
        if (depth <= 0.02 || std::hypot(uv[0] - c.cal.cx, uv[1] - c.cal.cy) > c.usable) continue;
        ++inside;
        lo = std::min(lo, uv[1]), hi = std::max(hi, uv[1]);
        if (j == 9) palmOff = c.cal.off_axis(uv);
    }
    if (inside < 15) return -1;
    constexpr int kMargin = 60;
    *y0 = std::clamp(int(lo) - kMargin, 0, c.cal.height), *y1 = std::clamp(int(hi) + kMargin, 0, c.cal.height);
    if (*y1 <= *y0) return -1;
    return inside - palmOff / 10;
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
    if (std::sscanf(s, "grow %f", &a) == 1) return p.grow = std::clamp(a, 0.f, 30.f) / 1000, true;
    if (!std::strcmp(s, "key off")) return p.key = false, true;
    if (std::sscanf(s, "key %f %f", &a, &b) == 2) return p.key = true, p.keyLo = std::clamp(a, 0.f, 2.f), p.keyHi = std::max(b, p.keyLo + 0.01f), true;
    if (std::sscanf(s, "gain %15s", word) == 1 && !std::strcmp(word, "auto")) return p.gain = 0, true;
    if (std::sscanf(s, "gain %f", &a) == 1) return p.gain = std::clamp(a, 0.1f, 8.f), true;
    if (std::sscanf(s, "bright %f", &a) == 1) return p.bright = std::clamp(a, 0.05f, 1.f), true;
    if (std::sscanf(s, "edge %f", &a) == 1) return p.edge = std::clamp(a, 0.01f, 1.f), true;
    if (std::sscanf(s, "tint %f %f %f", &a, &b, &c) == 3)
        return p.tint[0] = std::clamp(a, 0.f, 2.f), p.tint[1] = std::clamp(b, 0.f, 2.f), p.tint[2] = std::clamp(c, 0.f, 2.f), true;
    return false;
}

// What the GPU part takes for one camera a hand is drawn from (handview.cpp, Gpu::DrawCamera).
struct Use {
    bool ok = false;
    unsigned tex = 0;      // its texture (a GLuint)
    float to[16] = {};   // room -> camera (handcamera::RoomToCamera), GL order
    float f[4] = {}, k[4] = {}, s[4] = {};
    float gain = 1, palm = 0.5f;
};

// The camera hands' inputs: the calibrated cameras (read once), ft-camd's ring of their frames, which
// ring camera each is (ft-hands' sides.json, read again every 2 s), a texture per camera, and the look
// (the camera command). `Gpu` is ft-handview's GPU part: CamTexture(w, h) makes a grey texture and
// Upload(tex, w, y0, y1, rows) puts rows of a frame into it. A template, so this file makes no GPU
// call of its own and the tests can hand it a stand-in.
struct Feed {
    Params params;
    Ring ring;
    std::vector<Cam> cams;
    std::vector<unsigned> tex;
    int primary[2] = {-1, -1};   // each side's camera last drawn from
    bool loaded = false, failed = false;
    int64_t namesAt = INT64_MIN / 2;
    std::vector<uint8_t> rows;
    const char *why = "no camera ring (ft-camd)";

    // Ready to draw: the calibration, the ring and its names.
    template <class Gpu>
    bool Ready(Gpu &gpu, int64_t now) {
        if (!loaded && !failed) {
            std::map<std::string, Camera> cal;
            std::string err;
            if (!load_calibration(cal, err)) {
                std::fprintf(stderr, "handview: camera hands: no calibration (%s)\n", err.c_str());
                failed = true, why = "no camera calibration";
                return false;
            }
            for (const char *n : {"slam_left", "slam_right", "upper_left", "upper_right"}) {
                if (!cal.count(n)) continue;
                Cam c;
                c.name = n, c.cal = cal[n];
                c.usable = 0.47 * std::min(c.cal.width, c.cal.height);
                cams.push_back(c);
                tex.push_back(gpu.CamTexture(c.cal.width, c.cal.height));
            }
            loaded = true;
        }
        if (failed) return false;
        if (!ring.Check()) return why = "no camera ring (ft-camd)", namesAt = INT64_MIN / 2, false;
        if (now - namesAt >= 2'000'000'000) {
            namesAt = now;
            const auto names = RingNames(ReadFile(RunDir() + "/sides.json"));
            for (Cam &c : cams) {
                const auto it = names.find(c.name);
                c.ring = it == names.end() ? -1 : ring.Find(it->second);
            }
        }
        return true;
    }

    // The two cameras that see h best (seen with the head at `head`), their frames taken nearest
    // captureNs (CLOCK_MONOTONIC; rawOff = RAW - MONOTONIC) uploaded: false if no camera has it.
    template <class Gpu>
    bool Take(Gpu &gpu, int side, const handcut::Hand &h, const Mat &head, int64_t captureNs, int64_t rawOff, Use use[2]) {
        int best[2] = {-1, -1}, span[4][2] = {};
        double score[2] = {-1, -1};
        for (int ci = 0; ci < int(cams.size()) && ci < 4; ++ci) {
            if (cams[ci].ring < 0) continue;
            double sc = Score(cams[ci], h, head, &span[ci][0], &span[ci][1]);
            if (sc < 0) continue;
            if (ci == primary[side]) sc += 2;   // stay with the camera it had unless another is clearly better
            if (sc > score[0]) best[1] = best[0], score[1] = score[0], best[0] = ci, score[0] = sc;
            else if (sc > score[1]) best[1] = ci, score[1] = sc;
        }
        for (int k = 0; k < 2; ++k) {
            use[k] = Use{};
            if (best[k] < 0) continue;
            const Cam &c = cams[best[k]];
            const int y0 = span[best[k]][0], y1 = span[best[k]][1];
            int64_t at = 0;
            if (!ring.Read(c.ring, captureNs, rawOff, y0, y1, rows, &at)) continue;
            gpu.Upload(tex[best[k]], c.cal.width, y0, y1, rows.data());
            Use &u = use[k];
            u.ok = true, u.tex = tex[best[k]];
            RoomToCamera(c.cal, head, u.to);
            u.f[0] = float(c.cal.fx), u.f[1] = float(c.cal.fy), u.f[2] = float(c.cal.cx), u.f[3] = float(c.cal.cy);
            for (int i = 0; i < 4; ++i) u.k[i] = float(c.cal.k[i]);
            u.s[0] = float(c.cal.width), u.s[1] = float(c.cal.height), u.s[2] = float(c.usable);
            u.palm = PalmBrightness(c, h, head, rows, y0);
            u.gain = Gain(params, u.palm);
        }
        if (!use[0].ok && use[1].ok) std::swap(use[0], use[1]), std::swap(best[0], best[1]);
        if (!use[0].ok) return why = "no camera frame", false;
        primary[side] = best[0];
        return true;
    }
};

}  // namespace handcamera
