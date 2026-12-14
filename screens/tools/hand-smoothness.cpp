// hand-smoothness: replays recorded hands through ft-handview's pose path (handcut::Hands, handhold)
// on a simulated 90 Hz display and scores what would be drawn: how far it is from where the hand
// really was at each frame's photons (accuracy), and how evenly it moves from one display frame to the
// next (smoothness). No OpenVR, GPU or headset.
//
//   hand-smoothness HANDS.fhdump [--hz 90] [--photons-ms 15] [--ready-ms 4] [--jitter-ms 1] [--fade-ms MS] [--raw]
//
// --raw draws each frame as handcut::Hands predicts it, with no handhold (HANDS_VIEW_SMOOTH=0);
// --fade-ms tries another handhold::Params::fadeMs. HS_TRACE=1 in the environment prints the right
// palm's x, drawn and true (mm), each display frame. Build it in the release's container:
//   g++ -std=c++17 -O2 -Iscreens -o build/hand-smoothness screens/tools/hand-smoothness.cpp \
//       screens/handcut.cpp hands/track/calib.cpp -ljsoncpp
//
// The dump is the testbench's recording format (testbench/frame_testbench/record.py): "FHDUMP02", the
// hands and gestures files' sizes (u32 each), then per set both files' bytes and an int64 time (ns,
// CLOCK_MONOTONIC), taken as when ft-hands published it.
//
// The truth at a time is the recorded skeleton as the cameras saw it, interpolated between the two
// frames around it (unpredicted, in the room). Scores, per joint group (palm, fingertips, fingers):
//   err   the mean distance from the drawn joint to the truth at that display frame's photons (mm)
//   jerk  the mean size of the drawn joint's second difference from one display frame to the next,
//         over the truth's own (1 = as even as the hand; higher steps)
//   stall the display frames where the hand moved more than a millimetre but the drawn joint less than a
//         quarter of that (%)
// "fingers" is the fingertips less the palm: how the fingers and a turning wrist move, whatever the
// palm does.
// Only display frames with a hand drawn, the truth known on both sides, and no tracking gap count.
#include "../handcut.h"
#include "../handhold.h"
#include "../handtiming.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>

namespace {

struct Set {
    std::vector<uint8_t> hands, gestures;
    int64_t at = 0;
};

bool Load(const char *path, std::vector<Set> &sets) {
    FILE *f = std::fopen(path, "rb");
    if (!f) return std::perror(path), false;
    char magic[8];
    uint32_t sizes[2];
    if (std::fread(magic, 1, 8, f) != 8 || std::memcmp(magic, "FHDUMP02", 8) || std::fread(sizes, 4, 2, f) != 2)
        return std::fprintf(stderr, "%s: not an FHDUMP02 dump\n", path), std::fclose(f), false;
    for (;;) {
        Set s;
        s.hands.resize(sizes[0]), s.gestures.resize(sizes[1]);
        if (std::fread(s.hands.data(), 1, sizes[0], f) != sizes[0] || std::fread(s.gestures.data(), 1, sizes[1], f) != sizes[1] ||
            std::fread(&s.at, 8, 1, f) != 1)
            break;
        sets.push_back(std::move(s));
    }
    std::fclose(f);
    return !sets.empty();
}

// One side's recorded hands as the cameras saw them (handcut's seen(), in the room), by capture time.
struct Sample {
    int64_t ns;
    handcut::Hand h;
};

bool Truth(const std::vector<Sample> &track, int64_t ns, int64_t maxGapNs, float out[21][3]) {
    auto it = std::lower_bound(track.begin(), track.end(), ns, [](const Sample &s, int64_t t) { return s.ns < t; });
    if (it == track.begin() || it == track.end()) return false;
    const Sample &b = *it, &a = *(it - 1);
    if (b.ns - a.ns > maxGapNs) return false;
    const float t = float(double(ns - a.ns) / double(b.ns - a.ns));
    for (int j = 0; j < 21; ++j)
        for (int i = 0; i < 3; ++i) out[j][i] = a.h.p[j][i] + (b.h.p[j][i] - a.h.p[j][i]) * t;
    return true;
}

constexpr int kPalm[] = {0, 5, 9, 13, 17};
constexpr int kTips[] = {4, 8, 12, 16, 20};

struct Score {
    double err = 0, jerk = 0, truthJerk = 0;
    long n = 0, nj = 0, stalls = 0, moving = 0;
};

void Group(const float p[21][3], int g, double out[3]) {
    out[0] = out[1] = out[2] = 0;
    for (int k = 0; k < 5; ++k)
        for (int i = 0; i < 3; ++i) out[i] += p[g ? kTips[k] : kPalm[k]][i] / 5.0 - (g == 2 ? p[kPalm[k]][i] / 5.0 : 0);
}
constexpr const char *kGroups[] = {"palm", "tips", "fingers"};

double Dist(const double a[3], const double b[3]) {
    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

}  // namespace

int main(int argc, char **argv) {
    const char *path = nullptr;
    double hz = 90, photonsMs = 15, readyMs = 4, jitterMs = 1, fadeMs = -1;
    bool raw = false;
    const char *trace = std::getenv("HS_TRACE");
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto num = [&](double &v) { return i + 1 < argc ? (v = std::atof(argv[++i]), true) : false; };
        if (a == "--hz" && num(hz)) continue;
        if (a == "--photons-ms" && num(photonsMs)) continue;
        if (a == "--ready-ms" && num(readyMs)) continue;
        if (a == "--jitter-ms" && num(jitterMs)) continue;
        if (a == "--fade-ms" && num(fadeMs)) continue;
        if (a == "--raw") raw = true;
        else if (!path && a[0] != '-') path = argv[i];
        else return std::fprintf(stderr, "usage: hand-smoothness HANDS.fhdump [--hz 90] [--photons-ms 15] [--ready-ms 4] [--jitter-ms 1] [--raw]\n"), 2;
    }
    if (!path) return std::fprintf(stderr, "usage: hand-smoothness HANDS.fhdump [...]\n"), 2;
    std::vector<Set> sets;
    if (!Load(path, sets)) return 1;

    const handcut::Mat eye = {{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}}};
    // the truth: each set as seen, unpredicted
    std::vector<Sample> track[2];
    {
        handcut::Hands h;
        h.SetPrediction(false, 0);
        int64_t last = 0;
        for (const Set &s : sets) {
            h.Feed(s.hands.data(), s.hands.size(), reinterpret_cast<const fh_gestures_t *>(s.gestures.data()), eye, s.at);
            if (h.captureNs() == last) continue;
            last = h.captureNs();
            for (const handcut::Hand &x : h.seen()) track[x.right].push_back({x.captureNs, x});
        }
    }
    for (auto &t : track) std::sort(t.begin(), t.end(), [](const Sample &a, const Sample &b) { return a.ns < b.ns; });

    // the display: vsyncs every period; each tick wakes ready + compose + early before its vsync, give
    // or take the sleep's jitter, reads the newest set published by then, and draws for that vsync's photons
    const int64_t period = int64_t(1e9 / hz);
    const int64_t t0 = sets.front().at, t1 = sets.back().at;
    std::mt19937 rng(7);
    std::uniform_real_distribution<double> jitter(-jitterMs, jitterMs);
    handcut::Hands hands;
    handhold::Side hold[2];
    handhold::Params k;
    if (fadeMs >= 0) k.fadeMs = fadeMs;
    Score score[2][3];   // side, group (palm, tips)
    struct Drawn {
        bool ok = false;
        float p[21][3];
        float truth[21][3];
    };
    std::vector<Drawn> prev[2];
    size_t next = 0;
    long frames = 0;
    for (int64_t vsync = t0 + period; vsync < t1; vsync += period) {
        const int64_t tick = vsync - int64_t((readyMs + handtiming::kComposeS * 1e3 + handtiming::kWakeEarlyS * 1e3 + jitter(rng)) * 1e6);
        const int64_t photon = vsync + int64_t(photonsMs * 1e6);
        const Set *latest = nullptr;
        while (next < sets.size() && sets[next].at <= tick) latest = &sets[next++];
        hands.SetPrediction(true, (photon - tick) / 1e6);
        if (latest)
            hands.Feed(latest->hands.data(), latest->hands.size(), reinterpret_cast<const fh_gestures_t *>(latest->gestures.data()), eye, tick);
        else
            hands.Feed(nullptr, 0, nullptr, eye, tick);
        ++frames;
        for (int si = 0; si < 2; ++si) {
            const handcut::Hand *tracked = nullptr;
            for (const handcut::Hand &c : hands.shown())
                if (c.right == bool(si)) tracked = &c;
            const handcut::Hand *h = raw ? tracked : hold[si].Update(tracked, hands.frame(), tick, k);
            Drawn d;
            if (h && !hold[si].frozen() && Truth(track[si], photon, 60'000'000, d.truth)) {
                d.ok = true;
                std::memcpy(d.p, h->p, sizeof d.p);
            }
            if (trace && si == 1 && d.ok) {
                double a[3], b[3];
                Group(d.p, 0, a), Group(d.truth, 0, b);
                std::printf("T %.4f %d %.2f %.2f\n", (vsync - t0) / 1e9, latest ? 1 : 0, a[0] * 1000, b[0] * 1000);
            }
            auto &hist = prev[si];
            hist.push_back(d);
            if (hist.size() > 3) hist.erase(hist.begin());
            if (!d.ok) continue;
            for (int g = 0; g < 3; ++g) {
                Score &sc = score[si][g];
                double a[3], b[3];
                Group(d.p, g, a), Group(d.truth, g, b);
                sc.err += Dist(a, b), ++sc.n;
                if (hist.size() == 3 && hist[0].ok && hist[1].ok) {
                    double p0[3], p1[3], q0[3], q1[3];
                    Group(hist[0].p, g, p0), Group(hist[1].p, g, p1);
                    Group(hist[0].truth, g, q0), Group(hist[1].truth, g, q1);
                    double dd = 0, td = 0;
                    for (int i = 0; i < 3; ++i) {
                        const double x = a[i] - 2 * p1[i] + p0[i], y = b[i] - 2 * q1[i] + q0[i];
                        dd += x * x, td += y * y;
                    }
                    sc.jerk += std::sqrt(dd), sc.truthJerk += std::sqrt(td), ++sc.nj;
                    const double moved = Dist(b, q1), drawnMoved = Dist(a, p1);
                    if (moved > 0.001) {
                        ++sc.moving;
                        sc.stalls += drawnMoved < 0.25 * moved;
                    }
                }
            }
        }
    }
    std::printf("%s: %zu sets over %.1f s, %ld display frames at %.0f Hz%s\n", path, sets.size(), (t1 - t0) / 1e9, frames, hz,
                raw ? " (raw: no handhold)" : (" (fade " + std::to_string(k.fadeMs) + " ms)").c_str());
    std::printf("%-6s %-7s %8s %8s %8s %8s\n", "side", "group", "frames", "err mm", "jerk", "stall %");
    for (int si = 0; si < 2; ++si)
        for (int g = 0; g < 3; ++g) {
            const Score &sc = score[si][g];
            if (!sc.n) continue;
            std::printf("%-6s %-7s %8ld %8.2f %8.2f %8.1f\n", si ? "right" : "left", kGroups[g], sc.n, 1000 * sc.err / sc.n,
                        sc.truthJerk > 0 ? sc.jerk / sc.truthJerk : 0.0, sc.moving ? 100.0 * sc.stalls / sc.moving : 0.0);
        }
    return 0;
}
