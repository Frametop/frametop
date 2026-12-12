// Camera-only calibration. Derive widths from the tracking images already
// being uploaded, never from the colour frames (different exposure time).
#pragma once

#include "handcamera.h"
#include "handshape.h"

#include <filesystem>

namespace handcamera {

struct Size {
    double length = 0, span = 0;
    bool sane() const { return length >= .05 && length <= .125 && span >= .035 && span <= .095; }
    bool matches(Size other) const {
        return std::abs(length - other.length) < .12 * length && std::abs(span - other.span) < .16 * span;
    }
};

inline Size Measure(const handcut::Hand &h) {
    return {handshape::Dist3(h.p[0], h.p[9]), handshape::Dist3(h.p[5], h.p[17])};
}

struct Fit {
    Size size;
    std::array<float, 5> width{1, 1, 1, 1, 1};
};

inline std::string FitPath() {
    const char *state = std::getenv("XDG_STATE_HOME"), *home = std::getenv("HOME");
    const std::string dir = state && *state ? state : std::string(home ? home : "") + "/.local/state";
    return dir + "/frametop/hands/camera-fit";
}

using Pair = std::array<Fit, 2>;

inline Pair ReadFit(const std::string &path) {
    std::ifstream in(path);
    std::string tag;
    Pair pair;
    if (!(in >> tag) || tag != "camera-fit-1") return {};
    for (Fit &f : pair) {
        if (!(in >> f.size.length >> f.size.span) || !f.size.sane()) return {};
        for (float &w : f.width)
            if (!(in >> w) || !(w >= .8f && w <= 1.25f)) return {};
    }
    return pair;
}

inline bool SaveFit(const std::string &path, const Pair &pair) {
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
    if (ec) return false;
    std::string tmp = path + ".XXXXXX";
    int fd = mkstemp(tmp.data());
    if (fd < 0) return false;
    bool ok = dprintf(fd, "camera-fit-1\n") > 0;
    for (const Fit &f : pair)
        ok = ok && dprintf(fd, "%.6f %.6f %.5f %.5f %.5f %.5f %.5f\n", f.size.length, f.size.span,
                           f.width[0], f.width[1], f.width[2], f.width[3], f.width[4]) > 0;
    if (!close(fd) && ok && !rename(tmp.c_str(), path.c_str())) return true;
    unlink(tmp.c_str());
    return false;
}

// Cross a middle phalanx perpendicular to its image. Reject merged fingers,
// shadows, a badly off-centre projection and an edge outside the copied rows.
// Measure in pixels against the projected diameter at this particular lens angle.
inline float FingerWidth(const Cam &c, const Mat &head, const handcut::Hand &h, int finger,
                         const std::vector<uint8_t> &rows, int y0, float palm) {
    const int j = 2 + 4 * finger;
    float mid[3];
    for (int i = 0; i < 3; ++i) mid[i] = (h.p[j][i] + h.p[j+1][i]) * .5f;
    const Spot a = See(c, head, h.p[j]), b = See(c, head, h.p[j+1]), m = See(c, head, mid);
    const double len = std::hypot(b.x - a.x, b.y - a.y);
    if (!a.ok || !b.ok || !Usable(c, m) || len < 5 || palm < .08f) return 0;
    const double dx = (b.y - a.y) / len, dy = (a.x - b.x) / len;
    const double radius = (handcut::JointRadius(j) + handcut::JointRadius(j+1)) * .5 *
                          std::clamp(Measure(h).length / .0815, .7, 1.4);
    // Fisheye scale varies across the frame. Project a radius normal to
    // both the viewing ray and the bone, then take its image cross-section.
    const V3 ray = RoomToHead(head, mid) - c.cal.origin;
    const V3 bone = RoomToHead(head, h.p[j+1]) - RoomToHead(head, h.p[j]);
    const V3 across = unit({ray[1]*bone[2] - ray[2]*bone[1], ray[2]*bone[0] - ray[0]*bone[2],
                            ray[0]*bone[1] - ray[1]*bone[0]});
    double depth;
    const V2 edge1 = c.cal.project(ray + c.cal.origin + across * radius, &depth);
    const V2 edge2 = c.cal.project(ray + c.cal.origin - across * radius, &depth);
    const double expected = .5 * std::abs(dx * (edge1[0] - edge2[0]) + dy * (edge1[1] - edge2[1]));
    if (!(expected >= 3 && expected < 50)) return 0;
    const int w = c.cal.width, height = int(rows.size() / w);
    auto sample = [&](int t) {
        int x = int(std::floor(m.x + t * dx)), y = int(std::floor(m.y + t * dy)) - y0;
        return x >= 0 && x < w && y >= 0 && y < height ? int(rows[y * w + x]) : -1;
    };
    const double threshold = palm * 255 * .60;
    if (sample(0) < threshold * 1.25) return 0;
    auto edge = [&](int sign) {
        int prev = sample(0);
        for (int d = 1; d <= expected * 1.85; ++d) {
            int v = sample(d * sign);
            if (v < 0) return 0.;
            if (v < threshold) {
                int next = sample((d + 1) * sign);
                if (next < 0 || next >= threshold) return 0.;
                return d - (threshold - v) / (prev - v);
            }
            prev = v;
        }
        return 0.;
    };
    double l = edge(-1), r = edge(1), ratio = (l + r) / (2 * expected);
    if (std::min(l, r) < .38 * expected || std::abs(l - r) > expected || ratio < .62 || ratio > 1.5) return 0;
    return float(ratio);
}

struct Samples {
    std::vector<double> lengths, spans;
    std::vector<float> widths[5];
    int64_t first = 0, last = 0;

    template<class T> static T Median(std::vector<T> v) {
        auto mid = v.begin() + v.size() / 2;
        std::nth_element(v.begin(), mid, v.end());
        return *mid;
    }
    int reliable() const {
        int n = 0;
        for (auto &v : widths) n += v.size() >= 5;
        return n;
    }
    void Add(const Cam &c, const Mat &head, const handcut::Hand &h, const std::vector<uint8_t> &rows, int y0, float palm, int64_t at) {
        if (at <= last || lengths.size() >= 90) return;
        if (last && at - last > 200000000) *this = {};
        if (!first) first = at;
        last = at;
        Size s = Measure(h);
        lengths.push_back(s.length);
        spans.push_back(s.span);
        for (int i = 0; i < 5; ++i)
            if (float w = FingerWidth(c, head, h, i, rows, y0, palm)) widths[i].push_back(w);
    }
    double progress() const {
        return std::min({1., lengths.size() / 12., (last - first) / 650000000., reliable() / 3.});
    }
};

// Require an open, steady hand on each side, and two independent holds.
// Never overwrite a saved fit on a timeout, a tracking loss or a partial pose.
struct Calibration {
    enum Stage { Idle, Palms, Backs, Saved, Failed };
    Stage stage = Idle;
    std::string path;
    Pair fit;
    Samples samples[2][2];   // palm/back, left/right
    int64_t until = 0, last = 0, accept = 0;
    bool offered = false, mismatch = false, automatic = true;
    int different = 0;
    const char *hint[2] = {};
    explicit Calibration(std::string file = FitPath()) : path(file), fit(ReadFit(path)) {}
    bool active() const { return stage == Palms || stage == Backs; }
    Samples &current(int side) { return samples[stage == Backs][side]; }
    void Stop() {
        stage = Idle;
        accept = 0;
        for (auto &pose : samples) for (auto &s : pose) s = {};
    }
    void Start(int64_t now, bool manual) {
        Stop();
        stage = Palms;
        until = now + (manual ? 45000000000LL : 15000000000LL);
        offered = true;
        hint[0] = hint[1] = "Raise hand";
    }
    const char *Check(const handcut::Hand *h, const Mat &head) const {
        if (!h || !h->stereo || h->confidence < .65 || !Measure(*h).sane()) return "Raise hand";
        const V3 mid = (RoomToHead(head, h->p[0]) + RoomToHead(head, h->p[9])) * .5;
        if (mid[2] < -.50) return "Move closer";
        if (mid[2] > -.34) return "Move away";
        if (std::hypot(mid[0] - (h->right ? .115 : -.115), mid[1] + .080) > .065) return "Center here";
        double n[3];
        handshape::PalmNormal(*h, n);
        double facing = 0;
        for (int i = 0; i < 3; ++i) facing += n[i] * head.m[i][2];
        if ((stage == Backs ? -facing : facing) < .72) return "Turn hand";
        if (handshape::Openness(*h) < 1.55) return "Open hand";
        if (h->speed() > .20) return "Hold still";
        return nullptr;
    }
    void Finish(int64_t now) {
        Pair next;
        for (int side : {0, 1}) {
            auto &a = samples[0][side], &b = samples[1][side];
            Size one{Samples::Median(a.lengths), Samples::Median(a.spans)};
            Size two{Samples::Median(b.lengths), Samples::Median(b.spans)};
            if (!one.matches(two)) {
                Stop();
                stage = Failed;
                until = now + 4000000000LL;
                return;
            }
            Fit &f = next[side];
            f.size = {(one.length + two.length) / 2, (one.span + two.span) / 2};
            for (int i = 0; i < 5; ++i) {
                auto &u = a.widths[i], &v = b.widths[i];
                if (u.size() < 5 && v.size() < 5) continue;
                float x = u.size() >= 5 ? Samples::Median(u) : Samples::Median(v);
                float y = v.size() >= 5 ? Samples::Median(v) : x;
                if (std::abs(x - y) < .25f) f.width[i] = std::clamp((x + y) / 2, .8f, 1.25f);
            }
        }
        Stop();
        stage = SaveFit(path, next) ? Saved : Failed;
        if (stage == Saved) fit = next, mismatch = false;
        until = now + 3000000000LL;
    }
    void Tick(int64_t now, bool worn, bool allowed, int64_t at, const Mat &head, const std::vector<handcut::Hand> &hands) {
        if (!worn) offered = mismatch = false, different = 0;
        if (!worn || !allowed || (stage != Idle && now >= until)) {
            if (stage != Idle) Stop();
            return;
        }
        if (stage == Saved || stage == Failed || at <= last) return;
        const handcut::Hand *both[2] = {};
        for (const auto &h : hands) both[h.right] = &h;
        bool gap = at - last > 200000000;
        last = at;
        accept = 0;
        if (stage == Idle) {
            if (!automatic || offered) return;
            if (fit[0].size.sane()) {
                if (gap) different = 0;
                bool changed = false;
                for (auto *h : both) {
                    if (!h || !h->stereo || h->confidence < .65 || h->speed() > .25 ||
                        handshape::Openness(*h) < 1.55 || !Measure(*h).sane()) {
                        different = 0;
                        return;
                    }
                    changed |= !fit[h->right].size.matches(Measure(*h));
                }
                different = changed ? different + 1 : 0;
                if (different < 24) return;
                mismatch = true;
            } else if (!both[0] && !both[1]) return;
            Start(now, false);
        }
        for (int side : {0, 1}) hint[side] = Check(both[side], head);
        if (gap || hint[0] || hint[1]) {
            current(0) = {}, current(1) = {};
            if (hint[0] || hint[1]) return;
        }
        if (current(0).progress() >= 1 && current(1).progress() >= 1 &&
            at - std::min(current(0).last, current(1).last) < 200000000) {
            if (stage == Backs) return Finish(now);
            stage = Backs;
            until = now + 25000000000LL;
            hint[0] = hint[1] = "Turn hand";
            return;
        }
        for (int side : {0, 1}) {
            if (current(side).lengths.size() >= 24 && current(side).reliable() < 3) hint[side] = "Spread fingers";
            if (current(side).lengths.size() >= 90) current(side) = {};
        }
        accept = at;
    }
};

}  // namespace handcamera
