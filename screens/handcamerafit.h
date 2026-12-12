// Camera-only calibration. Use the tracking images already being uploaded.
// On a steady hand the colour cameras can resolve edges lost in infrared.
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
    const int w = c.cal.width;
    if (w <= 0 || rows.empty()) return 0;
    const int lines = int(rows.size() / w);
    const int height = c.colour ? lines * 2 / 3 : lines;
    // In front of a bright wall the background can have the same IR
    // brightness as the finger. Compare colour to this finger's centre,
    // averaging along the bone to reduce noise in the half-resolution UV.
    auto chroma = [&](int t, V2 &uv) {
        uv = {};
        for (int offset : {-2, 0, 2}) {
            int x = int(std::floor(m.x + t*dx - offset*dy));
            int y = int(std::floor(m.y + t*dy + offset*dx)) - y0;
            if (x < 0 || x >= w || y < 0 || y >= height) return false;
            size_t k = size_t(height + y/2) * w + (x & ~1);
            if (k + 1 >= rows.size()) return false;
            uv[0] += rows[k] / 3., uv[1] += rows[k+1] / 3.;
        }
        return true;
    };
    V2 centre{};
    if (c.colour && !chroma(0, centre)) return 0;
    // Positive inside, negative outside. Both edges must be visible in
    // the same camera. Never treat the limit of a crop as a finger edge.
    auto sample = [&](int t) -> double {
        if (c.colour) {
            V2 uv;
            return chroma(t, uv) ? 8. - norm(uv - centre) : NAN;
        }
        int x = int(std::floor(m.x + t * dx)), y = int(std::floor(m.y + t * dy)) - y0;
        if (x < 0 || x >= w || y < 0 || y >= height) return NAN;
        return rows[y * w + x] - palm * 255 * .60;
    };
    if (!c.colour && !(sample(0) >= palm * 255 * .15)) return 0;
    auto edge = [&](int sign) {
        double prev = sample(0);
        for (int d = 1; d <= expected * 1.85; ++d) {
            double v = sample(d * sign);
            if (!std::isfinite(v)) return 0.;
            if (v < 0) {
                if (!(sample((d + 1) * sign) < 0)) return 0.;
                return d + v / (prev - v);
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
    int64_t last = 0, held = 0;
    enum Source { Missing, Colour, Tracking } measured[5] = {};
    bool done = false;

    template<class T> static T Median(std::vector<T> v) {
        auto mid = v.begin() + v.size() / 2;
        std::nth_element(v.begin(), mid, v.end());
        return *mid;
    }
    void Add(const Cam &c, const Mat &head, const handcut::Hand &h, const std::vector<uint8_t> &rows, int y0, float palm, int64_t at) {
        if (done || at < last) return;
        if (at != last) {
            // A brief loss pauses just this hand. Count only time spent on
            // valid frames, never a long pause or two views of the same pose.
            if (last && at - last <= 200'000'000) held += std::min<int64_t>(at - last, 100'000'000);
            last = at;
            std::fill_n(measured, 5, Missing);
            if (lengths.size() < 90) {
                Size s = Measure(h);
                lengths.push_back(s.length);
                spans.push_back(s.span);
            }
        }
        // The other camera can see a gap hidden from the first. Use at most
        // one width per finger and exposure so it doesn't double the vote.
        for (int i = 0; i < 5; ++i) {
            const Source incoming = c.colour ? Colour : Tracking;
            if (measured[i] >= incoming || widths[i].size() >= 90) continue;
            if (float w = FingerWidth(c, head, h, i, rows, y0, palm)) {
                if (measured[i] == Missing) widths[i].push_back(w);
                else widths[i].back() = w;   // prefer the frame tracked at this instant
                measured[i] = incoming;
            }
        }
    }
    double progress() const {
        return std::min({1., lengths.size() / 8., held / 500000000.});
    }
};

// The positions are also the centres of the guide's palms in the headset.
constexpr double kFitX = .125, kFitY = -.09, kFitDepth = .42;

// Require an open, steady hand on each side, and two independent holds.
// Never overwrite a saved fit on a timeout, a tracking loss or a partial pose.
struct Calibration {
    enum Stage { Idle, Backs, Palms, Saved, Failed };
    Stage stage = Idle;
    std::string path;
    Pair fit;
    Samples samples[2][2];   // back/palm, left/right
    int64_t until = 0, last = 0, accept[2] = {}, readyAt = 0;
    bool offered = false, mismatch = false, automatic = true;
    int different = 0;
    const char *hint[2] = {};
    explicit Calibration(std::string file = FitPath()) : path(file), fit(ReadFit(path)) {}
    bool active() const { return stage == Palms || stage == Backs; }
    Samples &current(int side) { return samples[stage == Palms][side]; }
    void Stop() {
        stage = Idle;
        readyAt = 0;
        accept[0] = accept[1] = 0;
        for (auto &pose : samples) for (auto &s : pose) s = {};
    }
    void Start(int64_t now, bool manual) {
        Stop();
        stage = Backs;
        until = now + (manual ? 45'000'000'000LL : 20'000'000'000LL);
        offered = true;
        hint[0] = hint[1] = "Raise hand";
    }
    const char *Check(const handcut::Hand *h, const Mat &head) const {
        if (!h) return "Raise hand";
        if (!h->stereo || h->confidence < .55 || !Measure(*h).sane()) return "Face the headset";
        const V3 mid = (RoomToHead(head, h->p[0]) + RoomToHead(head, h->p[9])) * .5;
        if (mid[2] < -.55) return "Move closer";
        if (mid[2] > -.28) return "Move farther away";
        const double dx = mid[0] - (h->right ? kFitX : -kFitX), dy = mid[1] - kFitY;
        if (std::hypot(dx, dy) > .095) {
            if (std::abs(dy) > std::abs(dx)) return dy < 0 ? "Move up" : "Move down";
            return dx < 0 ? "Move right" : "Move left";
        }
        double n[3];
        handshape::PalmNormal(*h, n);
        double facing = 0;
        for (int i = 0; i < 3; ++i) facing += n[i] * head.m[i][2];
        if ((stage == Backs ? -facing : facing) < .60) return stage == Backs ? "Show back" : "Show palm";
        if (handshape::Openness(*h) < 1.48) return "Open hand";
        if (h->speed() > .32) return "Hold still";
        return nullptr;
    }
    // Either pose can supply each width. Do not block the turn prompt
    // because one side of a finger was in shadow or touching a neighbour.
    bool usableWidth(int side, int finger) const {
        const auto &u = samples[0][side].widths[finger], &v = samples[1][side].widths[finger];
        return u.size() + v.size() >= 5 &&
               (u.size() < 5 || v.size() < 5 || std::abs(Samples::Median(u) - Samples::Median(v)) < .25f);
    }
    int measuredFingers(int side) const {
        int n = 0;
        for (int i = 0; i < 5; ++i)
            n += usableWidth(side, i);
        return n;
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
                if (!usableWidth(side, i)) continue;
                u.insert(u.end(), v.begin(), v.end());
                f.width[i] = std::clamp(Samples::Median(u), .8f, 1.25f);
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
        accept[0] = accept[1] = 0;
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
        for (int side : {0, 1}) {
            auto &s = current(side);
            if (!s.done && s.progress() >= 1 && (stage == Backs || measuredFingers(side) >= 2)) s.done = true;
            if (s.done) {
                hint[side] = "Ready";
                continue;
            }
            hint[side] = Check(both[side], head);
            if (!hint[side]) {
                accept[side] = at;
                if (s.progress() >= 1) hint[side] = "Try a darker backdrop";
            }
        }
        if (current(0).done && current(1).done) {
            // Let both green outlines register before asking for the turn.
            if (!readyAt) readyAt = now;
            if (now - readyAt < 400'000'000) return;
            readyAt = 0;
            if (stage == Palms) return Finish(now);
            stage = Palms;
            until = now + 35'000'000'000LL;
            hint[0] = hint[1] = "Show palm";
        }
    }
};

}  // namespace handcamera
