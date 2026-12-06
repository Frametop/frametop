// ft-questtune: how the filters of Meta's Quest hand model's hands do on recorded runs (ft-handreplay --quest-runs):
// the landmark model's filter (track/handsmooth.h, on the model's points) against the model's own
// (track/questfilter.h), and the points unfiltered.
//
//   ft-questtune MODEL_DIR RUNS... [--ref S] [--ahead S] [NAME=VALUE...] [--against OTHER...]
//
// MODEL_DIR: the model's folder (its hand_model.json). NAME=VALUE: a QuestFilterParams field (pos_min, pos_beta,
// rot_min, rot_beta, ang_min, ang_beta, d_cutoff, sigma_ref, sigma_lo, sigma_hi).
//
// Each hand's runs in a row (no gap over 0.1 s, 30 at least) are a track. Its points unfiltered, smoothed both ways
// in time (a Gaussian, --ref seconds, 0.04), are where the hand was: the reference. Each filter's points are
// measured against it, at the fingertips and the palm's centre:
//   moving  frames where the reference fingertip moves faster than 0.2 m/s: the mean distance (mm), and the lag
//           (ms): how far back along its path the filtered point is, on average
//   fingers frames where the reference fingertip moves faster than 0.1 m/s against a palm slower than 0.1 m/s:
//           the same, of the fingertip against the palm
//   still   frames where it moves slower than 0.05 m/s: the mean distance (mm), and the shake: the rms of the
//           filtered point's second difference from frame to frame (mm), whatever the reference
//   ahead   the palm's centre carried on --ahead seconds (0.03), against the reference then (mm), on moving
//           frames: by the filter's velocity, and (carried) by the palm's velocity followed from the points as
//           the drawn hands follow it (screens/handcut.cpp: fhpredict::Blend, then fhpredict::Carry)
// The first and last three reference widths of a track aren't measured.
//
// --against OTHER...: as many runs files again, of the same recordings in the same order, run another way (one
// view against two, say): each run is matched to OTHER's of the same side and frame, and the unfiltered points'
// distance from them told (median, 90th percentile, at the fingertips and the palm's centre).
#include "handsmooth.h"
#include "questfilter.h"
#include "questgeom.h"
#include "questruns.h"
#include "../include/fh_predict.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace {

using Pts = std::array<V3, 21>;

struct Sums {
    double moving = 0, lag_num = 0, lag_den = 0, still = 0, jitter = 0, ahead = 0, finger = 0, finger_num = 0, finger_den = 0;
    int n_moving = 0, n_still = 0, n_ahead = 0, n_finger = 0;
    void print(const char *name) const {
        std::printf("  %-10s moving %5.1f mm, lag %5.1f ms | fingers %4.1f mm, lag %5.1f ms | still %4.2f mm, shake %5.3f mm | ahead %5.1f mm  (%d moving, %d fingers, %d still)\n", name,
                    n_moving ? moving / n_moving * 1000 : 0.0, lag_den > 0 ? lag_num / lag_den * 1000 : 0.0,
                    n_finger ? finger / n_finger * 1000 : 0.0, finger_den > 0 ? finger_num / finger_den * 1000 : 0.0,
                    n_still ? still / n_still * 1000 : 0.0, n_still ? std::sqrt(jitter / n_still) * 1000 : 0.0,
                    n_ahead ? ahead / n_ahead * 1000 : 0.0, n_moving, n_finger, n_still);
    }
};

V3 palm(const Pts &p) { return handsmooth::palm(p.data()); }

// the reference: PTS smoothed both ways, a Gaussian of SIGMA s
std::vector<Pts> reference(const std::vector<Pts> &pts, const std::vector<double> &t, double sigma) {
    std::vector<Pts> out(pts.size());
    for (size_t i = 0; i < pts.size(); ++i) {
        Pts sum{};
        double w = 0;
        for (size_t j = 0; j < pts.size(); ++j) {
            const double d = (t[j] - t[i]) / sigma;
            if (std::fabs(d) > 4) continue;
            const double k = std::exp(-0.5 * d * d);
            for (int p = 0; p < 21; ++p) sum[size_t(p)] = sum[size_t(p)] + pts[j][size_t(p)] * k;
            w += k;
        }
        for (int p = 0; p < 21; ++p) out[i][size_t(p)] = sum[size_t(p)] * (1 / w);
    }
    return out;
}

const int kTips[5] = {4, 8, 12, 16, 20};

// F against the reference Z over frames [lo, hi); LEAD how far F's palm is carried on AHEAD s (or empty)
void score(const std::vector<Pts> &F, const std::vector<V3> &lead, const std::vector<Pts> &Z, const std::vector<double> &t,
           size_t lo, size_t hi, double ahead, Sums &s) {
    for (size_t i = std::max<size_t>(lo, 1); i < hi; ++i) {
        const double dt = t[i] - t[i - 1];
        const V3 zpalm = palm(Z[i]), zpalm_v = (zpalm - palm(Z[i - 1])) * (1 / dt), fpalm = palm(F[i]);
        for (int k : kTips) {
            const V3 v = (Z[i][size_t(k)] - Z[i - 1][size_t(k)]) * (1 / dt);
            // a finger moving on a palm that rests: the tip against the palm
            const V3 rel_v = v - zpalm_v;
            if (norm(zpalm_v) < 0.1 && norm(rel_v) > 0.1) {
                const V3 e = (Z[i][size_t(k)] - zpalm) - (F[i][size_t(k)] - fpalm);
                s.finger += norm(e), ++s.n_finger;
                s.finger_num += dot(e, rel_v), s.finger_den += dot(rel_v, rel_v);
            }
            const double speed = norm(v);
            const V3 e = Z[i][size_t(k)] - F[i][size_t(k)];
            if (speed > 0.2) {
                s.moving += norm(e), ++s.n_moving;
                s.lag_num += dot(e, v), s.lag_den += dot(v, v);
            } else if (speed < 0.05) {
                s.still += norm(e), ++s.n_still;
                if (i + 1 < hi) {   // its second difference: how much it shakes
                    const V3 j = F[i + 1][size_t(k)] - F[i][size_t(k)] * 2 + F[i - 1][size_t(k)];
                    s.jitter += dot(j, j);
                }
            }
        }
        if (lead.empty()) continue;
        // the palm, carried on
        const double then = t[i] + ahead;
        size_t j = i;
        while (j + 1 < hi && t[j + 1] < then) ++j;
        if (j + 1 >= hi) continue;
        const double u = (then - t[j]) / (t[j + 1] - t[j]);
        const V3 zp = palm(Z[j]) + (palm(Z[j + 1]) - palm(Z[j])) * u;
        if (norm((palm(Z[i]) - palm(Z[i - 1])) * (1 / dt)) < 0.2) continue;
        s.ahead += norm(palm(F[i]) + lead[i] - zp), ++s.n_ahead;
    }
}

bool set_param(QuestFilterParams &p, const std::string &name, double v) {
    std::map<std::string, double *> f = {{"pos_min", &p.pos_min}, {"pos_beta", &p.pos_beta}, {"rot_min", &p.rot_min},
                                         {"rot_beta", &p.rot_beta}, {"ang_min", &p.ang_min}, {"ang_beta", &p.ang_beta},
                                         {"d_cutoff", &p.d_cutoff}, {"sigma_ref", &p.sigma_ref},
                                         {"sigma_lo", &p.sigma_k[0]}, {"sigma_hi", &p.sigma_k[1]}};
    if (!f.count(name)) return false;
    *f[name] = v;
    return true;
}

// --against: each file's runs against the other's of the same side and frame
bool compare(const quest::Skeleton &generic, const std::vector<std::string> &files, const std::vector<std::string> &against) {
    std::vector<double> tips, palms;
    size_t runs = 0;
    for (size_t f = 0; f < files.size(); ++f) {
        std::vector<QuestHands::Run> a, b;
        if (!questruns::read(files[f].c_str(), a) || !questruns::read(against[f].c_str(), b))
            return std::fprintf(stderr, "ft-questtune: %s or %s: not a runs file\n", files[f].c_str(), against[f].c_str()), false;
        std::map<std::pair<int64_t, bool>, const QuestHands::Run *> by_frame;
        for (const QuestHands::Run &r : b) by_frame[{r.t_ns, r.right}] = &r;
        runs += a.size();
        auto points = [&](const QuestHands::Run &r) {
            const quest::Skeleton skel = generic.scaled(r.scale);
            return quest::to_mediapipe(skel.skin(r.angles, r.wrist), skel.thumb_base(r.wrist));
        };
        for (const QuestHands::Run &r : a) {
            const auto it = by_frame.find({r.t_ns, r.right});
            if (it == by_frame.end()) continue;
            const Pts p = points(r), q = points(*it->second);
            for (int k : kTips) tips.push_back(norm(p[size_t(k)] - q[size_t(k)]) * 1000);
            palms.push_back(norm(palm(p) - palm(q)) * 1000);
        }
    }
    auto spread = [](std::vector<double> v) {
        if (v.empty()) return std::string("-");
        std::sort(v.begin(), v.end());
        char s[48];
        std::snprintf(s, sizeof s, "%.1f/%.1f", v[v.size() / 2], v[v.size() * 9 / 10]);
        return std::string(s);
    };
    std::printf("against: %zu of %zu runs matched; fingertips %s mm, palm %s mm apart (median/90th)\n", palms.size(), runs,
                spread(tips).c_str(), spread(palms).c_str());
    return true;
}

}  // namespace

int main(int argc, char **argv) {
    std::vector<std::string> files, against;
    bool others = false;
    std::string dir;
    double ref = 0.04, ahead = 0.03;
    QuestFilterParams params;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        const bool more = i + 1 < argc;
        const size_t eq = a.find('=');
        if (a == "--ref" && more) ref = std::atof(argv[++i]);
        else if (a == "--ahead" && more) ahead = std::atof(argv[++i]);
        else if (a == "--against") others = true;
        else if (eq != std::string::npos && a[0] != '/' && a[0] != '.') {
            if (!set_param(params, a.substr(0, eq), std::atof(a.c_str() + eq + 1)))
                return std::fprintf(stderr, "ft-questtune: no setting %s\n", a.substr(0, eq).c_str()), 2;
        } else if (dir.empty()) dir = a;
        else (others ? against : files).push_back(a);
    }
    if (dir.empty() || files.empty() || (others && against.size() != files.size()))
        return std::fprintf(stderr, "usage: ft-questtune MODEL_DIR RUNS... [--ref S] [--ahead S] [NAME=VALUE...] [--against OTHER...]\n"), 2;
    quest::Skeleton generic;
    std::string err;
    if (!generic.load(dir + "/hand_model.json", err)) return std::fprintf(stderr, "ft-questtune: %s\n", err.c_str()), 1;

    Sums total[4];
    const char *names[4] = {"unfiltered", "landmark", "quest", "carried"};
    const fhpredict::Params carry;
    int tracks = 0, frames = 0;
    double seconds = 0, sigma_sum = 0;
    for (const std::string &file : files) {
        std::vector<QuestHands::Run> runs;
        if (!questruns::read(file.c_str(), runs)) return std::fprintf(stderr, "ft-questtune: %s: not a runs file\n", file.c_str()), 1;
        std::map<int, std::vector<const QuestHands::Run *>> by_id;
        for (const QuestHands::Run &r : runs) by_id[r.id].push_back(&r);
        for (auto &[id, rs] : by_id) {
            for (size_t a = 0; a < rs.size();) {
                size_t b = a + 1;
                // a track: runs 0 < dt <= 100 ms apart (a repeated or backward time would divide by zero)
                while (b < rs.size() && rs[b]->t_ns > rs[b - 1]->t_ns && rs[b]->t_ns - rs[b - 1]->t_ns <= 100'000'000) ++b;
                if (b - a >= 30) {
                    std::vector<double> t;
                    std::vector<Pts> raw, lm, qf;
                    std::vector<V3> lm_lead, qf_lead, carried;
                    V3 cv{};
                    QuestFilter filter(params);
                    Pts smooth{};
                    V3 dpalm{};
                    for (size_t i = a; i < b; ++i) {
                        const QuestHands::Run &r = *rs[i];
                        const quest::Skeleton skel = generic.scaled(r.scale);
                        t.push_back(r.t_ns / 1e9);
                        raw.push_back(quest::to_mediapipe(skel.skin(r.angles, r.wrist), skel.thumb_base(r.wrist)));
                        if (i == a) smooth = raw.back(), dpalm = {0, 0, 0};
                        else handsmooth::step(smooth.data(), dpalm, raw.back().data(), t.back() - t[t.size() - 2]);
                        lm.push_back(smooth), lm_lead.push_back(dpalm * ahead);
                        const QuestFilter::Pose &f = filter.step(t.back(), {r.angles, r.wrist}, r.sigma);
                        qf.push_back(quest::to_mediapipe(skel.skin(f.angles, f.wrist), skel.thumb_base(f.wrist)));
                        qf_lead.push_back(filter.velocity_at(palm(qf.back())) * ahead);
                        if (i > a) {
                            const double dt = t.back() - t[t.size() - 2];
                            cv = cv + ((palm(qf.back()) - palm(qf[qf.size() - 2])) * (1 / dt) - cv) * fhpredict::Blend(dt);
                        }
                        carried.push_back(cv * fhpredict::Carry(norm(cv), ahead, carry));
                        for (float s : r.sigma) sigma_sum += s / 21;
                    }
                    const std::vector<Pts> Z = reference(raw, t, ref);
                    size_t lo = 0, hi = t.size();
                    while (lo < hi && t[lo] - t.front() < 3 * ref) ++lo;
                    while (hi > lo && t.back() - t[hi - 1] < 3 * ref) --hi;
                    score(raw, {}, Z, t, lo, hi, ahead, total[0]);
                    score(lm, lm_lead, Z, t, lo, hi, ahead, total[1]);
                    score(qf, qf_lead, Z, t, lo, hi, ahead, total[2]);
                    score(qf, carried, Z, t, lo, hi, ahead, total[3]);
                    ++tracks, frames += int(b - a), seconds += t.back() - t.front();
                }
                a = b;
            }
        }
    }
    std::printf("%d tracks, %d frames, %.1f s (%.1f frames/s), mean sigma %.4f\n", tracks, frames, seconds,
                seconds > 0 ? frames / seconds : 0.0, frames ? sigma_sum / frames : 0.0);
    for (int k = 0; k < 4; ++k) total[k].print(names[k]);
    if (others && !compare(generic, files, against)) return 1;
    return 0;
}
