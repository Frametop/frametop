// hand-smoothness: replays recorded hands through ft-handview's pose path (handcut::Hands, handhold and
// handflow) on a simulated display and scores what would be drawn: how far it is from where the hand
// really was at each display frame's photons, how late it effectively is, and how evenly it moves from
// one display frame to the next. No OpenVR, GPU or headset.
//
//   hand-smoothness HANDS.fhdump [--hz 90] [--photons-ms 15] [--ready-ms 4] [--jitter-ms 1]
//                   [--fade-ms MS] [--lead-ms MS] [--still MPS] [--raw]
//
// --raw draws each frame as handcut::Hands predicts it, with no handhold (HANDS_VIEW_SMOOTH=0).
// --fade-ms, --lead-ms and --still try other handhold::Params::fadeMs, handflow::Params::maxLeadMs
// (0: the fingers aren't carried on) and handflow::Params::stillMps. Build it in the release's container:
//   g++ -std=c++17 -O2 -Iscreens -o build/hand-smoothness screens/tools/hand-smoothness.cpp
//       screens/handcut.cpp hands/track/calib.cpp -ljsoncpp
//
// The dump is the testbench's recording format (testbench/frame_testbench/record.py): "FHDUMP02", the
// hands and gestures files' sizes (u32 each), then per set both files' bytes and an int64 time (ns,
// CLOCK_MONOTONIC), taken as when ft-hands published it.
//
// The truth at a time is the recorded skeleton as the cameras saw it, interpolated between the two
// frames around it (unpredicted, in the room; it is the tracker's own output, not the hand itself).
// Points scored: the palm's centre; the five fingertips; the fingers, each fingertip less the palm's
// centre (how the fingers and a turning wrist move, whatever the palm does). For each:
//   err     the mean distance from the drawn point to the truth at that display frame's photons (mm),
//           and its 99th percentile
//   late    the delay d (ms) at which the drawn points are nearest the truth at the photons less d
//   jerk    the mean size of a point's second difference from one display frame to the next, over the
//           truth's own (1 = as even as the hand; higher steps)
//   stall   the display frames where the point moved more than half a millimetre (the palm: one) but
//           was drawn moving less than a quarter of that (%)
//   still   how far a point still in the truth (under 0.15 mm a frame) is drawn moving, mm a frame
// Only display frames with a hand drawn (not held), the truth known, and no tracking gap count.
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

bool Truth(const std::vector<Sample> &track, int64_t ns, float out[21][3]) {
    auto it = std::lower_bound(track.begin(), track.end(), ns, [](const Sample &s, int64_t t) { return s.ns < t; });
    if (it == track.begin() || it == track.end()) return false;
    const Sample &b = *it, &a = *(it - 1);
    if (b.ns - a.ns > 60'000'000) return false;
    const float t = float(double(ns - a.ns) / double(b.ns - a.ns));
    for (int j = 0; j < 21; ++j)
        for (int i = 0; i < 3; ++i) out[j][i] = a.h.p[j][i] + (b.h.p[j][i] - a.h.p[j][i]) * t;
    return true;
}

constexpr int kPalm[] = {0, 5, 9, 13, 17};
constexpr int kTips[] = {4, 8, 12, 16, 20};
constexpr const char *kGroups[] = {"palm", "tips", "fingers"};

// Group g's points of a pose: the palm's centre (1), the fingertips (5), or the fingertips less the palm (5).
int Points(const float p[21][3], int g, double out[5][3]) {
    double palm[3] = {};
    for (int j : kPalm)
        for (int i = 0; i < 3; ++i) palm[i] += p[j][i] / 5.0;
    if (g == 0) return std::copy(palm, palm + 3, out[0]), 1;
    for (int k = 0; k < 5; ++k)
        for (int i = 0; i < 3; ++i) out[k][i] = p[kTips[k]][i] - (g == 2 ? palm[i] : 0);
    return 5;
}

double Dist(const double a[3], const double b[3]) {
    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

struct Row {   // one side's display frame
    bool ok = false;
    int64_t photon = 0;
    float p[21][3], truth[21][3];
};

void Score(const std::vector<Sample> *track, const std::vector<Row> *rows, int g) {
    double err = 0, jerk = 0, truthJerk = 0, still = 0;
    long n = 0, moving = 0, stalls = 0, nStill = 0;
    std::vector<float> errs;
    const double moveM = g ? 0.0005 : 0.001;
    for (int si = 0; si < 2; ++si) {
        const std::vector<Row> &r = rows[si];
        for (size_t f = 0; f < r.size(); ++f) {
            if (!r[f].ok) continue;
            double a[5][3], b[5][3];
            const int m = Points(r[f].p, g, a);
            Points(r[f].truth, g, b);
            for (int q = 0; q < m; ++q) err += Dist(a[q], b[q]), ++n, errs.push_back(float(Dist(a[q], b[q])));
            if (f < 2 || !r[f - 1].ok || !r[f - 2].ok) continue;
            double a1[5][3], a2[5][3], b1[5][3], b2[5][3];
            Points(r[f - 1].p, g, a1), Points(r[f - 2].p, g, a2);
            Points(r[f - 1].truth, g, b1), Points(r[f - 2].truth, g, b2);
            for (int q = 0; q < m; ++q) {
                double dd = 0, td = 0;
                for (int i = 0; i < 3; ++i) {
                    const double x = a[q][i] - 2 * a1[q][i] + a2[q][i], y = b[q][i] - 2 * b1[q][i] + b2[q][i];
                    dd += x * x, td += y * y;
                }
                jerk += std::sqrt(dd), truthJerk += std::sqrt(td);
                const double moved = Dist(b[q], b1[q]), drawn = Dist(a[q], a1[q]);
                if (moved < 0.00015) still += drawn, ++nStill;
                if (moved > moveM) ++moving, stalls += drawn < 0.25 * moved;
            }
        }
    }
    if (!n) return;
    // the effective delay: the d the drawn points are nearest the truth d before their photons
    double best = 1e9;
    int late = 0;
    for (int d = -20; d <= 100; ++d) {
        double e = 0;
        long c = 0;
        for (int si = 0; si < 2; ++si)
            for (const Row &r : rows[si]) {
                float t[21][3];
                if (!r.ok || !Truth(track[si], r.photon - int64_t(d) * 1'000'000, t)) continue;
                double a[5][3], b[5][3];
                const int m = Points(r.p, g, a);
                Points(t, g, b);
                for (int q = 0; q < m; ++q) e += Dist(a[q], b[q]), ++c;
            }
        if (c && e / c < best) best = e / c, late = d;
    }
    std::sort(errs.begin(), errs.end());
    std::printf("%-8s %8.2f %8.1f %6d %8.2f %8.1f %8.3f\n", kGroups[g], 1000 * err / n, 1000 * errs[errs.size() * 99 / 100], late,
                truthJerk > 0 ? jerk / truthJerk : 0.0, moving ? 100.0 * stalls / moving : 0.0, nStill ? 1000 * still / nStill : 0.0);
}

}  // namespace

int main(int argc, char **argv) {
    const char *path = nullptr;
    double hz = 90, photonsMs = 15, readyMs = 4, jitterMs = 1, fadeMs = -1, palmFadeMs = -1, leadMs = -1, still = -1;
    bool raw = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto num = [&](double &v) { return i + 1 < argc ? (v = std::atof(argv[++i]), true) : false; };
        if ((a == "--hz" && num(hz)) || (a == "--photons-ms" && num(photonsMs)) || (a == "--ready-ms" && num(readyMs)) ||
            (a == "--jitter-ms" && num(jitterMs)) || (a == "--fade-ms" && num(fadeMs)) || (a == "--palm-fade-ms" && num(palmFadeMs)) || (a == "--lead-ms" && num(leadMs)) ||
            (a == "--still" && num(still)))
            continue;
        if (a == "--raw") raw = true;
        else if (!path && a[0] != '-') path = argv[i];
        else return std::fprintf(stderr, "usage: hand-smoothness HANDS.fhdump [--hz 90] [--photons-ms 15] [--ready-ms 4] [--jitter-ms 1] [--fade-ms MS] [--lead-ms MS] [--still MPS] [--raw]\n"), 2;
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
    if (palmFadeMs >= 0) k.palmFadeMs = palmFadeMs;
    if (leadMs >= 0) k.flow.maxLeadMs = leadMs, k.flow.minLeadMs = std::min(k.flow.minLeadMs, -leadMs);
    if (leadMs == 0) k.flow.minLeadMs = 0;
    if (still >= 0) k.flow.stillMps = still;
    std::vector<Row> rows[2];
    size_t next = 0;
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
        for (int si = 0; si < 2; ++si) {
            const handcut::Hand *tracked = nullptr;
            for (const handcut::Hand &c : hands.shown())
                if (c.right == bool(si)) tracked = &c;
            const handcut::Hand *h = raw ? tracked : hold[si].Update(tracked, hands.frame(), tick, k);
            Row r;
            r.photon = photon;
            if (h && !hold[si].frozen() && Truth(track[si], photon, r.truth)) {
                r.ok = true;
                std::memcpy(r.p, h->p, sizeof r.p);
            }
            rows[si].push_back(r);
        }
    }
    const std::string how = raw ? "raw (no handhold)"
                                : "fade " + std::to_string(int(k.palmFadeMs)) + " ms (palm) " + std::to_string(int(k.fadeMs)) + " ms (shape), fingers carried up to " + std::to_string(int(k.flow.maxLeadMs)) + " ms";
    std::printf("%s: %zu sets over %.1f s, %.0f Hz display, %s\n", path, sets.size(), (t1 - t0) / 1e9, hz, how.c_str());
    std::printf("%-8s %8s %8s %6s %8s %8s %8s\n", "points", "err mm", "p99 mm", "late", "jerk", "stall %", "still mm");
    for (int g = 0; g < 3; ++g) Score(track, rows, g);
    return 0;
}
