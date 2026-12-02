// Glitches put into a recording's measurements on purpose, for ft-fitreplay --glitch: the kinds
// the flag reports rank highest (a depth jump, a finger drawn onto its neighbour, a fingertip
// off in depth), each for 1-4 frames on a hand that was tracking cleanly. The fit runs once on
// the recording as it is and once with the glitches; what the glitched run publishes against
// the clean run says how much of each glitch gets through, with no labels needed.
#pragma once

#include "fitdump.h"
#include "handmodel.h"
#include "moteval.h"

#include <cstdio>
#include <map>
#include <random>
#include <vector>

namespace glitch {

enum Kind { kDepth, kFinger, kTip, kKinds };
inline constexpr const char *kNames[kKinds] = {"depth jump (one view, 12-20% off)", "finger on its neighbour",
                                               "fingertip 3-5 cm off in depth"};
constexpr int kAfter = 6;   // frames after a glitch counted as its aftermath

class Injector {
public:
    explicit Injector(unsigned seed = 1) : rng_(seed) {}
    // Per record, in the dump's order: the glitch on it (-1 none) and frames since one ended (0: none lately).
    std::vector<int8_t> kind, after;

    // The measurement to fit for the dump's next record.
    skel::Obs next(const fitdump::Rec &r) {
        Hand &h = hands_[r.id];
        skel::Obs o = r.obs;
        const bool clean = o.nviews >= 2 && o.residual >= 0 && o.residual < 0.004;
        if (o.t_ns - h.last_ns > moteval::kGapNs) h = Hand{};
        h.last_ns = o.t_ns;
        int8_t k = -1, a = 0;
        if (h.left == 0 && h.clean >= 15 && clean && o.t_ns - h.end_ns > 1'200'000'000) {
            h.kind = int(rng_() % kKinds), h.left = 1 + int(rng_() % 4);
            h.sign = rng_() % 2 ? 1 : -1, h.amount = std::uniform_real_distribution<>(0, 1)(rng_);
            h.finger = 1 + int(rng_() % 4);
            h.since = 0;
        }
        if (h.left > 0) {
            k = int8_t(h.kind);
            corrupt(h, o);
            if (--h.left == 0) h.end_ns = o.t_ns, h.since = 1, h.clean = 0;
        } else {
            h.clean = clean ? h.clean + 1 : 0;
            if (h.since > 0 && h.since <= kAfter) a = int8_t(h.since++), k = int8_t(h.kind);
        }
        kind.push_back(a ? -1 : k), after.push_back(a), kind_any_.push_back(k);
        return o;
    }
    // The glitch a record is in or just after (-1 neither).
    int near(size_t i) const { return kind_any_[i]; }

private:
    struct Hand {
        int64_t last_ns = 0, end_ns = 0;
        int clean = 0, left = 0, kind = 0, sign = 1, finger = 1, since = 0;
        double amount = 0;
    };
    void corrupt(const Hand &h, skel::Obs &o) const {
        if (h.kind == kDepth) {   // one camera's view, its depth from the hand's size, wrong
            const V3 c = o.cams[0];
            const double k = 1 + h.sign * (0.12 + 0.08 * h.amount);
            for (V3 &p : o.pts) p = c + (p - c) * k;
            for (double &r : o.res_pt) r = -1;
            o.residual = -1, o.nviews = 1, o.ncams = 1, o.eye = c;
        } else if (h.kind == kFinger) {   // a hidden finger drawn where the one beside it is
            const int n = h.finger == 4 ? 3 : h.finger == 1 ? 2 : h.finger + h.sign;
            const int a = skel::kChainBase[h.finger], b = skel::kChainBase[n];
            for (int j = 1; j <= 3; ++j) o.pts[a + j] = o.pts[b + j] + (o.pts[a] - o.pts[b]) * 0.15;
        } else {   // one fingertip matched wrong between the views: off along the line of sight
            const int tip = skel::kChainBase[h.finger] + 3;
            o.pts[tip] = o.pts[tip] + unit(o.pts[tip] - o.eye) * (h.sign * (0.03 + 0.02 * h.amount));
        }
    }
    std::mt19937 rng_;
    std::map<int, Hand> hands_;
    std::vector<int8_t> kind_any_;
};

// clean, dirty: the two runs' samples, record for record.
inline void report(const std::vector<moteval::Sample> &clean, const std::vector<moteval::Sample> &dirty, const Injector &inj,
                   FILE *out = stdout) {
    auto worst = [](const V3 *a, const V3 *b) {
        double w = 0;
        for (int i = 0; i < 21; ++i) w = std::max(w, norm(a[i] - b[i]));
        return w * 1000;
    };
    std::fprintf(out, "injected glitches, the worst landmark's error against the clean run, mm (median / p90):\n");
    for (int k = 0; k < kKinds; ++k) {
        moteval::Stat in, during, after;
        int events = 0;
        for (size_t i = 0; i < clean.size() && i < dirty.size(); ++i) {
            if (!clean[i].fit.valid || !dirty[i].fit.valid) continue;
            if (inj.kind[i] == k) {
                in.add(worst(dirty[i].obs.pts, clean[i].obs.pts)), during.add(worst(dirty[i].fit.pts, clean[i].fit.pts));
                events += i == 0 || inj.near(i - 1) != k || inj.after[i - 1] > 0;
            } else if (inj.after[i] && inj.near(i) == k) {
                after.add(worst(dirty[i].fit.pts, clean[i].fit.pts));
            }
        }
        std::fprintf(out, "    %-36s measured %5.1f /%5.1f   published %5.1f /%5.1f   the %d frames after %5.1f /%5.1f   (%zu frames)\n", kNames[k],
                     in.q(.5), in.q(.9), during.q(.5), during.q(.9), kAfter, after.q(.5), after.q(.9), during.n());
        (void)events;
    }
}

}   // namespace glitch
