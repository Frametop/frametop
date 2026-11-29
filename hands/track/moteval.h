// Motion measures for the fitted hand, for ft-fitreplay: how well a pose predicted ahead matches
// where the hand then was, how often the published pose is one a hand can't make, and how much
// of an injected glitch gets through. skeval.h measures the fit itself (cost, bone lengths,
// jitter); this measures what the hand's readers see over time.
//
// The reference a pose is held against is either frame-hands' auto-labels (--labels: one
// teacher, triangulated, smoothed both ways in time and fitted; not ground truth, and its bones
// differ a little from ours, so errors have a floor of several mm) or, without labels, the
// measured landmarks smoothed both ways in time (no lag, but the measurement's own glitches
// are in it).
#pragma once

#include "fitdump.h"
#include "handgeom.h"
#include "handmodel.h"
#include "skeleton.h"

#include <json/json.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace moteval {

constexpr int kTips[5] = {4, 8, 12, 16, 20};
constexpr int64_t kGapNs = 75'000'000;   // samples further apart than this aren't one run (a 30 Hz recording with a set skipped is 67 ms)

inline V3 palm(const V3 *p) { return (p[0] + p[5] + p[9] + p[13] + p[17]) * 0.2; }

// One hand after one fit.
struct Sample {
    int id = 0;
    skel::Obs obs;
    skel::Fit fit;
    int ref = -1;          // its reference track (Eval::tracks), -1 none
    uint32_t hidden = 0;   // labels: bit per landmark the labels call hidden in a camera the tracker used
    bool has_hidden = false;
};

struct RefPoint {
    int64_t t_ns;
    V3 kp[21];
};

struct Stat {
    std::vector<double> v;
    void add(double x) { v.push_back(x); }
    size_t n() const { return v.size(); }
    double mean() const {
        double s = 0;
        for (double x : v) s += x;
        return v.empty() ? 0 : s / v.size();
    }
    double rms() const {
        double s = 0;
        for (double x : v) s += x * x;
        return v.empty() ? 0 : std::sqrt(s / v.size());
    }
    double q(double p) {
        if (v.empty()) return 0;
        const size_t k = std::min(v.size() - 1, size_t(p * v.size()));
        std::nth_element(v.begin(), v.begin() + k, v.end());
        return v[k];
    }
    // share of values over x, percent
    double over(double x) const {
        size_t c = 0;
        for (double y : v) c += y > x;
        return v.empty() ? 0 : 100.0 * c / v.size();
    }
};

// A way to say where a hand will be `ahead` seconds after a sample.
struct Predictor {
    const char *name;
    void (*fn)(const Sample &, double ahead, V3 out[21]);
};

// No prediction: the published pose as it is.
inline void predict_hold(const Sample &s, double, V3 out[21]) { std::copy(s.fit.pts, s.fit.pts + 21, out); }

// Every joint moved by the skeleton filter's own palm velocity (Fit::vel, smoothed at 1.5 Hz),
// fading out under 5-10 cm/s: what a reader of the hands file's version 2 can do.
inline void predict_palm(const Sample &s, double ahead, V3 out[21]) {
    const double gain = std::clamp((norm(s.fit.vel) - 0.05) / 0.05, 0.0, 1.0);
    for (int i = 0; i < 21; ++i) out[i] = s.fit.pts[i] + s.fit.vel * (gain * std::min(ahead, 0.12));
}

class Eval {
public:
    std::vector<Sample> samples;
    std::vector<std::vector<RefPoint>> tracks;
    bool labelled = false;

    // frame-hands' labels.jsonl; `dump` names the cameras. Several files add up (a recording labelled in cuts).
    bool load_labels(const std::string &path, const fitdump::File &dump) {
        std::ifstream f(path);
        if (!f) return false;
        std::string line;
        Json::CharReaderBuilder b;
        std::map<std::pair<std::string, int>, int> keys;
        while (std::getline(f, line)) {
            Json::Value v;
            std::string e;
            std::istringstream in(line);
            if (!Json::parseFromStream(b, in, &v, &e)) continue;
            const int64_t t = v["t_ns"].asInt64();
            for (const Json::Value &h : v["hands"]) {
                if (h["conf"].asDouble() < 0.3) continue;
                Label l;
                const auto key = std::make_pair(v["seg"].asString(), h["track"].asInt() * 2 + (h["side"].asString() == "R"));
                const auto it = keys.find(key);
                l.track = it != keys.end() ? it->second : (keys[key] = int(tracks.size()), tracks.emplace_back(), int(tracks.size()) - 1);
                RefPoint p;
                p.t_ns = t;
                for (int i = 0; i < 21; ++i)
                    for (int k = 0; k < 3; ++k) p.kp[i][k] = h["kp3d"][i][k].asDouble();
                for (size_t c = 0; c < dump.cams.size() && c < 8; ++c) {
                    const Json::Value &vis = h["cams"][dump.cams[c].name]["vis"];
                    for (int i = 0; i < 21 && vis.isArray(); ++i)
                        if (vis[i].asInt() == 1) l.hidden[c] |= 1u << i;
                }
                tracks[l.track].push_back(p);
                labels_[t].push_back(l);
            }
        }
        for (auto &tr : tracks) std::sort(tr.begin(), tr.end(), [](auto &a, auto &b) { return a.t_ns < b.t_ns; });
        return labelled = true;
    }

    void add(int id, const skel::Obs &o, const skel::Fit &f, const fitdump::File &dump) {
        Sample s;
        s.id = id, s.obs = o, s.fit = f;
        if (labelled) {   // the labels nearest in time (they come at 30 Hz), the hand whose wrist is nearest then
            auto it = labels_.lower_bound(o.t_ns);
            if (it != labels_.begin() && (it == labels_.end() || o.t_ns - std::prev(it)->first < it->first - o.t_ns)) --it;
            double bd = 0.06;
            if (it != labels_.end() && std::llabs(it->first - o.t_ns) <= kGapNs / 2)
                for (const Label &l : it->second) {
                    V3 ref[21];
                    if (!ref_at(l.track, o.t_ns, ref)) continue;
                    const double d = norm(ref[0] - o.pts[0]);
                    if (d >= bd) continue;
                    bd = d, s.ref = l.track, s.hidden = 0, s.has_hidden = true;
                    for (int c = 0; c < o.ncams; ++c) {
                        const int k = dump.cam(o.cams[c]);
                        if (k >= 0 && k < 8) s.hidden |= l.hidden[k];
                    }
                }
        }
        samples.push_back(s);
    }

    // Without labels: each run of a tracked hand, its measured landmarks smoothed both ways.
    void self_reference() {
        if (labelled) return;
        std::map<int, std::vector<size_t>> by_id;
        for (size_t i = 0; i < samples.size(); ++i) by_id[samples[i].id].push_back(i);
        constexpr double w[5] = {1 / 16.0, 4 / 16.0, 6 / 16.0, 4 / 16.0, 1 / 16.0};
        for (auto &[id, idx] : by_id) {
            (void)id;
            size_t a = 0;
            while (a < idx.size()) {
                size_t b = a + 1;
                while (b < idx.size() && samples[idx[b]].obs.t_ns - samples[idx[b - 1]].obs.t_ns < kGapNs) ++b;
                if (b - a >= 5) {
                    tracks.emplace_back();
                    for (size_t k = a + 2; k + 2 < b; ++k) {
                        RefPoint p;
                        p.t_ns = samples[idx[k]].obs.t_ns;
                        for (int i = 0; i < 21; ++i) {
                            p.kp[i] = {0, 0, 0};
                            for (int j = -2; j <= 2; ++j) p.kp[i] = p.kp[i] + samples[idx[k + j]].obs.pts[i] * w[j + 2];
                        }
                        tracks.back().push_back(p);
                        samples[idx[k]].ref = int(tracks.size()) - 1;
                    }
                }
                a = b;
            }
        }
    }

    // The reference track's landmarks at time t (between two of its points no further apart than kGapNs).
    bool ref_at(int track, int64_t t, V3 out[21]) const {
        if (track < 0) return false;
        const auto &tr = tracks[track];
        auto it = std::lower_bound(tr.begin(), tr.end(), t, [](const RefPoint &p, int64_t t) { return p.t_ns < t; });
        if (it == tr.end()) return false;
        if (it->t_ns == t) return std::copy(it->kp, it->kp + 21, out), true;
        if (it == tr.begin()) return false;
        const RefPoint &p1 = *it, &p0 = *(it - 1);
        if (p1.t_ns - p0.t_ns > kGapNs) return false;
        const double u = double(t - p0.t_ns) / double(p1.t_ns - p0.t_ns);
        for (int i = 0; i < 21; ++i) out[i] = p0.kp[i] + (p1.kp[i] - p0.kp[i]) * u;
        return true;
    }

    // What the reference hand is doing at t: 0 at rest (palm and fingertips under 3 cm/s), 2 moving
    // (either over 25 cm/s), 1 between, -1 unknown.
    int motion(int track, int64_t t, double *palm_speed = nullptr) const {
        V3 a[21], b[21];
        constexpr int64_t h = 25'000'000;
        if (!ref_at(track, t - h, a) || !ref_at(track, t + h, b)) return -1;
        const V3 dp = palm(b) - palm(a);
        const double ps = norm(dp) / 0.05;
        double ts = 0;
        for (int tip : kTips) ts = std::max(ts, norm((b[tip] - a[tip]) - dp) / 0.05);
        if (palm_speed) *palm_speed = ps;
        return ps > 0.25 || ts > 0.25 ? 2 : ps < 0.03 && ts < 0.03 ? 0 : 1;
    }

    void report(const std::vector<Predictor> &predictors, FILE *out = stdout) const;

private:
    struct Label {
        int track = -1;
        uint32_t hidden[8] = {};   // per dump camera
    };
    std::map<int64_t, std::vector<Label>> labels_;
};

inline void Eval::report(const std::vector<Predictor> &predictors, FILE *out) const {
    int valid = 0, with_ref = 0;
    double us = 0;
    for (const Sample &s : samples) valid += s.fit.valid, with_ref += s.fit.valid && s.ref >= 0, us += s.fit.valid ? s.fit.us : 0;
    std::fprintf(out, "motion measures: %zu hand frames, %d fitted (%.1f us a fit), %d with a reference (%s)\n", samples.size(), valid,
                 us / std::max(valid, 1), with_ref, labelled ? "the labels" : "the measured landmarks, smoothed both ways");

    // 1. Where the published pose is against the reference now: all landmarks, the fingertips,
    // and (labels) the landmarks the labels call hidden.
    {
        Stat all[3], tips[3], hid[2], vis[2];   // [measured, fitted before filtering, published]
        for (const Sample &s : samples) {
            V3 ref[21];
            if (!s.fit.valid || !ref_at(s.ref, s.obs.t_ns, ref)) continue;
            const V3 *P[3] = {s.obs.pts, s.fit.raw, s.fit.pts};
            for (int v = 0; v < 3; ++v) {
                double e = 0, et = 0;
                for (int i = 0; i < 21; ++i) e += norm(P[v][i] - ref[i]) / 21;
                for (int tip : kTips) et += norm(P[v][tip] - ref[tip]) / 5;
                all[v].add(e * 1000), tips[v].add(et * 1000);
            }
            if (s.has_hidden)
                for (int i = 1; i < 21; ++i)
                    for (int v = 0; v < 2; ++v) (s.hidden >> i & 1 ? hid[v] : vis[v]).add(norm(P[v ? 2 : 0][i] - ref[i]) * 1000);
        }
        std::fprintf(out, "against the reference now, mm (median / p90): measured, fitted, published\n");
        std::fprintf(out, "    all landmarks   %5.1f /%5.1f   %5.1f /%5.1f   %5.1f /%5.1f\n", all[0].q(.5), all[0].q(.9), all[1].q(.5),
                     all[1].q(.9), all[2].q(.5), all[2].q(.9));
        std::fprintf(out, "    fingertips      %5.1f /%5.1f   %5.1f /%5.1f   %5.1f /%5.1f\n", tips[0].q(.5), tips[0].q(.9), tips[1].q(.5),
                     tips[1].q(.9), tips[2].q(.5), tips[2].q(.9));
        if (hid[0].n())
            std::fprintf(out,
                         "    hidden landmarks (%zu; the labels' call): measured %.1f / %.1f, published %.1f / %.1f; seen (%zu): %.1f / "
                         "%.1f, %.1f / %.1f\n",
                         hid[0].n(), hid[0].q(.5), hid[0].q(.9), hid[1].q(.5), hid[1].q(.9), vis[0].n(), vis[0].q(.5), vis[0].q(.9),
                         vis[1].q(.5), vis[1].q(.9));
    }
    // One view's distance comes from the hand's size in the image: how far the palm is from the
    // reference in the frames one camera saw, and in the first ones after a view goes.
    {
        Stat one[2], first[2], two[2];   // [measured, published]
        std::map<int, int> run;          // per hand: frames in a row in one view
        for (const Sample &s : samples) {
            int &r = run[s.id];
            r = s.fit.valid && s.obs.nviews == 1 ? r + 1 : 0;
            V3 ref[21];
            if (!s.fit.valid || !ref_at(s.ref, s.obs.t_ns, ref)) continue;
            const double e[2] = {norm(palm(s.obs.pts) - palm(ref)) * 1000, norm(palm(s.fit.pts) - palm(ref)) * 1000};
            for (int v = 0; v < 2; ++v) {
                (s.obs.nviews == 1 ? one : two)[v].add(e[v]);
                if (r >= 1 && r <= 3) first[v].add(e[v]);
            }
        }
        if (one[0].n())
            std::fprintf(out,
                         "    the palm in one view (%zu): measured %.1f / %.1f, published %.1f / %.1f; its first 3 frames (%zu): %.1f / %.1f, "
                         "%.1f / %.1f; in two views: %.1f / %.1f, %.1f / %.1f\n",
                         one[0].n(), one[0].q(.5), one[0].q(.9), one[1].q(.5), one[1].q(.9), first[0].n(), first[0].q(.5), first[0].q(.9),
                         first[1].q(.5), first[1].q(.9), two[0].q(.5), two[0].q(.9), two[1].q(.5), two[1].q(.9));
    }

    // The fit's own call of which landmarks are hidden (trust.h), against the labels'.
    {
        long tp = 0, fp = 0, fn = 0, doubted = 0, n = 0;
        for (const Sample &s : samples) {
            if (!s.fit.valid || !s.has_hidden) continue;
            for (int i = 1; i < 21; ++i) {
                const bool ours = s.fit.hidden >> i & 1, theirs = s.hidden >> i & 1;
                tp += ours && theirs, fp += ours && !theirs, fn += !ours && theirs, doubted += s.fit.doubted >> i & 1, ++n;
            }
        }
        if (tp + fp)
            std::fprintf(out, "occlusion: of the landmarks the fit calls hidden, %.0f%% are in the labels; of the labels', the fit calls %.0f%%; "
                              "doubted for a jump: %.2f%% of landmarks\n",
                         100.0 * tp / std::max(tp + fp, 1L), 100.0 * tp / std::max(tp + fn, 1L), 100.0 * doubted / std::max(n, 1L));
    }

    // 2. Prediction: each predictor's pose for t + ahead against the reference then. The palm's
    // centre and the fingertips, over every sample and over the ones where the hand moves; at
    // rest, how much the predicted index tip jumps from one frame to the next.
    std::fprintf(out, "predicted ahead against the reference then, mm (median / p90): palm, fingertips; moving: palm, fingertips; "
                      "at rest: the index tip's step rms (-: no hand was); moving, the reference's motion left unpredicted: the palm's, the fingertips' against the palm; moving slowly: how rough the index tip's path is, rms\n");
    for (const double ahead_ms : {0.0, 30.0, 60.0, 100.0}) {
        const int64_t ahead_ns = int64_t(ahead_ms * 1e6);
        for (const Predictor &p : predictors) {
            if (ahead_ms == 0 && p.fn != predict_hold) continue;
            Stat pe, te, pm, tm, step, left_palm, left_fingers, rough;
            std::map<int, std::pair<int64_t, V3>> last;   // per hand id: the last resting prediction
            struct Slow {
                int64_t t = 0;
                int n = 0;
                V3 a{}, b{};   // the index tip's last two predictions
            };
            std::map<int, Slow> slow;   // per hand id, while it moves slowly
            for (const Sample &s : samples) {
                if (!s.fit.valid) continue;
                V3 pred[21];
                p.fn(s, ahead_ms / 1000, pred);
                const int m = motion(s.ref, s.obs.t_ns);
                if (m == 0) {
                    auto it = last.find(s.id);
                    if (it != last.end() && s.obs.t_ns - it->second.first < kGapNs) step.add(norm(pred[8] - it->second.second) * 1000);
                    last[s.id] = {s.obs.t_ns, pred[8]};
                } else {
                    last.erase(s.id);
                }
                // A hand moving slowly (neither at rest nor moving) is where a prediction's noise
                // shows: how far the predicted index tip is from the middle of its neighbours in time.
                Slow &sl = slow[s.id];
                if (m != 1 || s.obs.t_ns - sl.t > kGapNs) sl.n = 0;
                if (m == 1) {
                    if (sl.n >= 2) rough.add(norm(sl.b - (sl.a + pred[8]) * 0.5) * 1000);
                    sl.a = sl.b, sl.b = pred[8], sl.t = s.obs.t_ns, ++sl.n;
                }
                V3 ref[21];
                if (!ref_at(s.ref, s.obs.t_ns + ahead_ns, ref)) continue;
                const double e = norm(palm(pred) - palm(ref)) * 1000;
                double et = 0;
                for (int tip : kTips) et += norm(pred[tip] - ref[tip]) / 5 * 1000;
                pe.add(e), te.add(et);
                if (m != 2) continue;
                pm.add(e), tm.add(et);
                // The reference's own motion over the time ahead, and how much of it the prediction
                // did not make: where the reference sits against the published pose drops out. The
                // fingers' is the fingertips' motion against the palm (bending, and the palm's turn).
                V3 now[21];
                if (!ref_at(s.ref, s.obs.t_ns, now)) continue;
                const V3 pp = palm(pred) - palm(s.fit.pts), rp = palm(ref) - palm(now);
                left_palm.add(norm(pp - rp) * 1000);
                double lf = 0;
                for (int tip : kTips) lf += norm((pred[tip] - s.fit.pts[tip] - pp) - (ref[tip] - now[tip] - rp)) / 5 * 1000;
                left_fingers.add(lf);
            }
            char rest[16] = "-";   // no hand at rest: no step to give
            if (step.n()) std::snprintf(rest, sizeof rest, "%.2f", step.rms());
            std::fprintf(out, "    +%3.0f ms %-6s %5.1f /%5.1f  %5.1f /%5.1f   moving (%zu) %5.1f /%5.1f  %5.1f /%5.1f   step %s", ahead_ms,
                         p.name, pe.q(.5), pe.q(.9), te.q(.5), te.q(.9), pm.n(), pm.q(.5), pm.q(.9), tm.q(.5), tm.q(.9), rest);
            if (ahead_ms > 0)
                std::fprintf(out, "   left %5.1f /%5.1f  %5.1f /%5.1f   rough %.2f", left_palm.q(.5), left_palm.q(.9), left_fingers.q(.5),
                             left_fingers.q(.9), rough.rms());
            std::fprintf(out, "\n");
        }
    }

    // 3. Poses a hand can't make, in the published pose.
    {
        Stat pen, pen_fingers, pen_in, pen_ref, couple, ang_speed, tip_speed, limit;
        int n = 0, palm_jumps = 0, depth_steps = 0, steps = 0;
        std::map<int, const Sample *> prev;
        for (const Sample &s : samples) {
            if (!s.fit.valid) continue;
            ++n;
            const skel::Fit &f = s.fit;
            pen.add(handgeom::deepest_contact(f.pts, f.radius).depth * 1000);
            pen_fingers.add(handgeom::deepest_contact(f.pts, f.radius, false).depth * 1000);
            pen_in.add(handgeom::deepest_contact(s.obs.pts, f.radius).depth * 1000);
            if (V3 ref[21]; ref_at(s.ref, s.obs.t_ns, ref)) pen_ref.add(handgeom::deepest_contact(ref, f.radius).depth * 1000);
            for (int ch = 1; ch < 5; ++ch) couple.add(std::fabs(f.qp[skel::dip_q(ch)] - 0.67 * f.qp[skel::pip_q(ch)]) / skel::D);
            int at_limit = 0;
            for (int ch = 0; ch < 5; ++ch) {
                int nd;
                const skel::Dof *dofs = skel::chain_dofs(ch, &nd);
                for (int d = 0; d < nd; ++d) {
                    const double q = f.qp[skel::kChainQ[ch] + d];
                    at_limit += q < dofs[d].lo + 0.5 * skel::D || q > dofs[d].hi - 0.5 * skel::D;
                }
            }
            limit.add(at_limit);
            const auto it = prev.find(s.id);
            if (it != prev.end() && s.obs.t_ns - it->second->obs.t_ns < kGapNs && s.obs.t_ns > it->second->obs.t_ns) {
                const skel::Fit &g = it->second->fit;
                const double dt = (s.obs.t_ns - it->second->obs.t_ns) / 1e9;
                ++steps;
                double w = 0, v = 0;
                for (int a = 0; a < skel::kAngles; ++a) w = std::max(w, std::fabs(f.qp[a] - g.qp[a]) / dt);
                for (int tip : kTips) v = std::max(v, norm(f.Rf.t() * (f.pts[tip] - f.cf) - g.Rf.t() * (g.pts[tip] - g.cf)) / dt);
                ang_speed.add(w), tip_speed.add(v);
                const V3 d = f.cf - g.cf, ray = unit(f.cf - s.obs.eye);
                const double along = std::fabs(dot(d, ray)), across = norm(d - ray * dot(d, ray));
                palm_jumps += norm(d) > 0.15 || norm(d) / dt > 6;
                depth_steps += along > 0.02 && along > 3 * across;
            }
            prev[s.id] = &s;
        }
        std::fprintf(out, "poses a hand can't make (published pose, %d frames, %d steps between frames):\n", n, steps);
        std::fprintf(out, "    fingers inside each other (handgeom.h): %.2f%% of frames, by over 2 mm %.2f%% (p99 %.1f mm), without the thumb's %.2f%%, %.2f%%; measured %.2f%%, %.2f%%; the reference %.2f%%, %.2f%%\n",
                     pen.over(0), pen.over(2), pen.q(.99), pen_fingers.over(0), pen_fingers.over(2), pen_in.over(0), pen_in.over(2), pen_ref.over(0), pen_ref.over(2));
        std::fprintf(out, "    fingertip joint against 2/3 of the middle joint: off by a median %.1f deg, p90 %.1f, over 35 deg %.2f%% of fingers\n",
                     couple.q(.5), couple.q(.9), couple.over(35));
        std::fprintf(out, "    angles at a limit: %.2f a frame, any %.1f%% of frames\n", limit.mean(), limit.over(0.5));
        std::fprintf(out, "    fastest joint: p99 %.1f rad/s, over 35 rad/s %.2f%% of steps; fastest fingertip in the palm: p99 %.2f m/s, over 3 m/s %.2f%%\n",
                     ang_speed.q(.99), ang_speed.over(35), tip_speed.q(.99), tip_speed.over(3));
        std::fprintf(out, "    palm jumps (15 cm or 6 m/s): %d (%.3f%%); depth steps (2 cm along the view, 3x the step across): %d (%.3f%%)\n", palm_jumps,
                     100.0 * palm_jumps / std::max(steps, 1), depth_steps, 100.0 * depth_steps / std::max(steps, 1));
    }
}

}   // namespace moteval
