// How far each Arcturus colour lens's picture sits off the tracked hand, kept per lens so a hand
// crossing from one lens to the other doesn't jump (user, 2026-12-12: "when I move my hand between
// the left and the right camera views ... my hand teleports half an inch").
//
// handregistration.h measures, on every colour frame, how far the primary colour lens's picture of
// the hand sits from where its calibration puts it (RegisterColour, against the tracking camera the
// hand was found in). That offset was the hand's alone: it was cleared whenever the hand changed
// lens or tracking camera, and the other lens, drawn near the picture's edge, got none. Here each
// pair (colour lens, tracking camera) keeps what was learned:
//   - Live (always on): the motion-free offset handregistration.h settles on, eased over about a
//     second. A hand that starts drawing from a lens starts from this (For), and the second lens is
//     drawn with it too.
//   - The fit (Mode Measure or Apply): one new colour exposure in kEvery (15) per hand, with the
//     hand still and seen by two tracking cameras, measures both lenses against the same tracking
//     frame. Once a pair has kMinFit samples spread over the picture and over distance, the
//     weighted median of half of them is checked against the other half: it counts only if it
//     brings those samples nearer than the correction in use by a fifth or more (kBetter). Measure
//     reports it; Apply also uses it where the live offset is unknown or stale, and keeps it across
//     restarts (handlensfitfile.h). Each correction is at most kMaxDeg (0.5 degrees) each way, and
//     an applied one that makes the newest samples worse than none is rolled back to the one before.
//
// A hand only pins down where each lens's picture sits, not why: a lens turned a little, a hand
// tracked a little off and the two cameras' different moments all look alike here, so this moves
// the pictures' lookup only. The tracked hand, gestures and SteamVR's own calibration stay as they
// are, and so do the lenses' baseline, focal lengths and distortion, which a hand can't separate
// from its own depth and size.
//
// No I/O or GPU here (tests/handlensfit-test.cpp).
#pragma once

#include "../hands/track/geom.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace lensfit {

enum class Mode { Off, Measure, Apply };

inline const char *Name(Mode m) { return m == Mode::Off ? "off" : m == Mode::Apply ? "apply" : "measure"; }
inline bool ParseMode(const std::string &s, Mode *out) {
    if (s == "off") *out = Mode::Off;
    else if (s == "measure" || s.empty()) *out = Mode::Measure;
    else if (s == "apply") *out = Mode::Apply;
    else return false;
    return true;
}

constexpr int kEvery = 15;           // one new colour exposure in this many is measured
constexpr size_t kWindow = 600;      // samples kept per pair
constexpr size_t kMinFit = 120;      // before a fit is tried
constexpr size_t kRefit = 30;        // new samples between fits
constexpr size_t kCheck = 60;        // newest samples an applied correction is checked on
constexpr double kMaxDeg = 0.5;      // the largest correction each way
constexpr double kBetter = 0.8;      // a fit must bring held-out samples this much nearer
constexpr double kLiveTau = 1.0;     // s, the live offset's easing
constexpr double kLiveStale = 60.0;  // s, after which the live offset no longer counts
constexpr double kStrong = 0.2;      // RegisterColour's strength a measurement needs
constexpr double kFrameS = 0.05;     // s, the most evidence one match is (a frame, and a slow one)

// What a lens's correction is worth to a hand that starts drawing from it.
struct Prior {
    V2 offset{};
    double confidence = 0;   // 0: nothing known
};

// One measurement of a lens: where its picture of a still hand sits off its calibration.
struct Sample {
    V2 offset{};       // colour pixels, against the uncorrected calibration
    double strength = 0;
    double u = 0, v = 0;   // the palm in the lens's picture, 0..1
    double depth = 0;      // m, head to palm
};

// What a fit found, for the log and the file.
struct Fit {
    bool tried = false, better = false, clamped = false;
    V2 offset{};
    double before = 0, after = 0;   // median distance (px) of the held-out samples from the correction in use, and from this
    std::string why;
};

namespace detail {

inline double Median(std::vector<double> v) {
    if (v.empty()) return 0;
    const size_t m = v.size() / 2;
    std::nth_element(v.begin(), v.begin() + m, v.end());
    return v[m];
}

// The median of one axis, each sample counting by its strength.
inline double WeightedMedian(std::vector<std::pair<double, double>> v) {
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    double total = 0;
    for (const auto &e : v) total += e.second;
    double run = 0;
    for (const auto &e : v)
        if ((run += e.second) >= total / 2) return e.first;
    return v.back().first;
}

// Which of the nine places in the picture and three distance bands a sample is from: place * 3 + band.
template <class S>
int Group(const S &e) {
    const int cx = std::clamp(int(e.u * 3), 0, 2), cy = std::clamp(int(e.v * 3), 0, 2);
    return (cy * 3 + cx) * 3 + (e.depth < .35 ? 0 : e.depth < .5 ? 1 : 2);
}

// What a sample weighs against the others: a place and distance counts once however long a hand
// rests there, so a sample weighs 1 / how many share its group; but a group speaks with its full
// word only with kGroupFull samples (a few samples across a cell or band edge are a few samples,
// not four places), so never more than 1 / `full`. `full` is kGroupFull for a whole window, and its
// share of that for part of one (each half of Evaluate's takes half a place's samples).
constexpr int kGroupFull = 8;   // Spread's samples for a place or distance to count
template <class S>
std::vector<double> Weights(const std::vector<S> &s, int full = kGroupFull) {
    int count[27] = {};
    for (const S &e : s) ++count[Group(e)];
    std::vector<double> w;
    for (const S &e : s) w.push_back(1. / std::max(count[Group(e)], full));
    return w;
}

// How far the samples sit from `about` (px): the median, by their Weights alone (not strength).
template <class S>
double Spread(const std::vector<S> &s, V2 about, int full = kGroupFull) {
    const std::vector<double> w = Weights(s, full);
    std::vector<std::pair<double, double>> d;
    for (size_t i = 0; i < s.size(); ++i) d.emplace_back(norm(s[i].offset - about), w[i]);
    return WeightedMedian(std::move(d));
}

}  // namespace detail

// Are the samples spread enough to fit? Three ninths of the picture and two of three distance
// bands (nearer than 35 cm, to 50, farther), each with a few samples. A lens offset seen from one
// spot and one distance can't be told from the hand's own error there.
inline bool Spread(const std::deque<Sample> &s, std::string *why) {
    int cells[9] = {}, bands[3] = {};
    for (const Sample &e : s) {
        const int g = detail::Group(e);
        ++cells[g / 3], ++bands[g % 3];
    }
    const int places = int(std::count_if(cells, cells + 9, [](int n) { return n >= 8; }));
    const int depths = int(std::count_if(bands, bands + 3, [](int n) { return n >= 8; }));
    if (places >= 3 && depths >= 2) return true;
    if (why) *why = "spread: " + std::to_string(places) + "/3 places, " + std::to_string(depths) + "/2 distances";
    return false;
}

// A fit of `s` (oldest first): the strength-weighted median of every other sample, checked on the
// rest against `current`, the correction in use. limit: the largest correction (px) each way. Each
// place and distance counts alike in both (detail::Weights): one pose's own tracking error, however
// long the hand rests there, mustn't pass for the lens's.
inline Fit Evaluate(const std::deque<Sample> &s, V2 current, V2 limit) {
    Fit f;
    if (s.size() < kMinFit) return f.why = std::to_string(s.size()) + "/" + std::to_string(kMinFit) + " samples", f;
    if (!Spread(s, &f.why)) return f;
    f.tried = true;
    std::vector<Sample> fit, held;
    for (size_t i = 0; i < s.size(); ++i) (i % 2 ? held : fit).push_back(s[i]);
    // Every other sample each: a place Spread passed with kGroupFull has half of them in each half.
    constexpr int kHalfFull = detail::kGroupFull / 2;
    const std::vector<double> weight = detail::Weights(fit, kHalfFull);
    std::vector<std::pair<double, double>> x, y;
    for (size_t i = 0; i < fit.size(); ++i) {
        const double w = fit[i].strength * weight[i];
        x.emplace_back(fit[i].offset[0], w);
        y.emplace_back(fit[i].offset[1], w);
    }
    f.offset = {detail::WeightedMedian(x), detail::WeightedMedian(y)};
    for (int k = 0; k < 2; ++k) {
        const double c = std::clamp(f.offset[k], -limit[k], limit[k]);
        f.clamped = f.clamped || c != f.offset[k];
        f.offset[k] = c;
    }
    f.before = detail::Spread(held, current, kHalfFull);
    f.after = detail::Spread(held, f.offset, kHalfFull);
    f.better = f.after <= kBetter * f.before;
    char line[160];
    std::snprintf(line, sizeof line, "%+.1f,%+.1f px%s: held out %.1f -> %.1f px", f.offset[0], f.offset[1],
                  f.clamped ? " (at the limit)" : "", f.before, f.after);
    f.why = line;
    return f;
}

// Every pair's live offset, samples and fit. Lenses and tracking cameras are their indices in the
// feed's cameras (handcamerafeed.h), which stay put while it runs.
class Lenses {
public:
    struct Pair {
        V2 live{};
        double weight = 0;   // how much evidence the live offset has (saturates at 5)
        int64_t liveAt = 0;
        std::deque<Sample> samples;
        size_t fresh = 0;    // samples since the last fit
        int checks = 0;      // samples since the applied correction was last checked (each pair its own: one
                             // counter for all of them, with two lenses taking turns, never reached one)
        V2 applied{}, previous{};
        bool hasApplied = false, hasPrevious = false;
        Fit last;            // the last fit tried, applied or not
        int accepted = 0, rollbacks = 0;
    };

    Mode mode = Mode::Measure;

    // The exposure a side drew from its primary colour lens this frame: true on one new exposure in kEvery.
    bool Due(int side, int64_t exposure) {
        if (mode == Mode::Off || side < 0 || side > 1 || exposure == lastExposure_[side]) return false;
        lastExposure_[side] = exposure;
        return ++count_[side] % kEvery == 0;
    }

    // handregistration.h's motion-free offset for the pair this frame, with the strength of the
    // frame's match; weak matches teach nothing.
    void Learn(int rgb, int ir, V2 offset, double strength, int64_t ns) {
        if (strength < kStrong || rgb < 0 || ir < 0) return;
        Pair &p = pairs_[{rgb, ir}];
        const double dt = (ns - p.liveAt) * 1e-9;
        // a first match (or one after a minute without) is a frame's word, as each one after it is
        if (!p.liveAt || dt < 0 || dt > kLiveStale) p.live = offset, p.weight = strength * kFrameS / kLiveTau;
        else {
            const double k = (1 - std::exp(-dt / kLiveTau)) * strength;
            p.live = p.live + (offset - p.live) * k;
            // a frame's worth of evidence at most: time between matches isn't more of them
            p.weight = std::min(5., p.weight * std::exp(-dt / kLiveStale) + strength * std::min(dt, kFrameS) / kLiveTau);
        }
        p.liveAt = ns;
    }

    // What a hand drawing from lens rgb, keyed by tracking camera ir, should start from: the pair's
    // live offset while it's fresh, else (Apply) its fit, else the lens's best with another
    // tracking camera. ir < 0: any.
    Prior For(int rgb, int ir, int64_t ns) const {
        Prior best;
        for (const auto &[key, p] : pairs_) {
            if (key.first != rgb || (ir >= 0 && key.second != ir)) continue;
            Prior here = Of(p, ns);
            if (ir < 0) here.confidence *= .7;   // another tracking camera's
            if (here.confidence > best.confidence) best = here;
        }
        if (best.confidence <= 0 && ir >= 0) best = For(rgb, -1, ns);
        return best;
    }

    // What Add did: kChanged, the pair's applied correction changed (save it); kFitted, a fit was
    // tried (the log may say what it found). A fit that only reports (Measure) changes nothing.
    static constexpr int kChanged = 1, kFitted = 2;

    // A measurement from the sampler. limit: kMaxDeg in this lens's pixels.
    int Add(int rgb, int ir, const Sample &s, V2 limit) {
        if (mode == Mode::Off || s.strength < kStrong || rgb < 0 || ir < 0) return 0;
        Pair &p = pairs_[{rgb, ir}];
        p.samples.push_back(s);
        while (p.samples.size() > kWindow) p.samples.pop_front();
        int did = 0;
        if (mode == Mode::Apply && p.hasApplied && p.samples.size() >= kCheck && ++p.checks % 10 == 0 && Check(p)) did = kChanged;
        if (++p.fresh < kRefit && p.last.tried) return did;
        p.fresh = 0;
        const V2 current = mode == Mode::Apply && p.hasApplied ? p.applied : V2{};
        p.last = Evaluate(p.samples, current, limit);
        if (p.last.tried) did |= kFitted;
        if (!p.last.better || mode != Mode::Apply) return did;
        p.previous = p.applied, p.hasPrevious = p.hasApplied;
        p.applied = p.last.offset, p.hasApplied = true;
        ++p.accepted;
        return did | kChanged;
    }

    // From the file (handlensfitfile.h), in this lens's pixels.
    void Restore(int rgb, int ir, V2 applied, bool hasPrevious, V2 previous) {
        Pair &p = pairs_[{rgb, ir}];
        p.applied = applied, p.hasApplied = true;
        p.previous = previous, p.hasPrevious = hasPrevious;
    }

    // XRService moved a lens (handcamerafeed.h's refresh): every offset of it moves with its
    // calibration, by `delta` px, so what was learned keeps pointing at the same picture.
    void Rebase(int rgb, V2 delta) {
        for (auto &[key, p] : pairs_) {
            if (key.first != rgb) continue;
            p.live = p.live + delta;
            if (p.hasApplied) p.applied = p.applied + delta;
            if (p.hasPrevious) p.previous = p.previous + delta;
            for (Sample &s : p.samples) s.offset = s.offset + delta;
        }
    }

    void Reset() { pairs_.clear(); }
    const std::map<std::pair<int, int>, Pair> &pairs() const { return pairs_; }

private:
    std::map<std::pair<int, int>, Pair> pairs_;
    int64_t lastExposure_[2] = {0, 0};
    int count_[2] = {0, 0};

    Prior Of(const Pair &p, int64_t ns) const {
        const double age = (ns - p.liveAt) * 1e-9;
        // Over an applied correction the live offset speaks only once it's as sure as that is: a
        // lens a fit knows never drops to less sure for a hand's first few matches there.
        constexpr double kApplied = .8;   // how sure an applied correction is
        const bool applied = mode == Mode::Apply && p.hasApplied;
        if (p.liveAt && age >= 0 && age < kLiveStale && p.weight > 0) {
            const double c = std::min(1., p.weight * std::exp(-age / kLiveStale) / 2);
            if (!applied || c >= kApplied) return {p.live, c};
        }
        if (applied) return {p.applied, kApplied};
        return {};
    }

    // An applied correction that brings the newest samples further than none (or than the one
    // before it) goes back to the better of those.
    bool Check(Pair &p) {
        const std::vector<Sample> newest(p.samples.end() - kCheck, p.samples.end());
        const double now = detail::Spread(newest, p.applied);
        const double none = detail::Spread(newest, V2{});
        const double before = p.hasPrevious ? detail::Spread(newest, p.previous) : none;
        if (now <= 1.1 * std::min(none, before)) return false;
        p.applied = p.hasPrevious && before < none ? p.previous : V2{};
        p.hasApplied = p.hasPrevious && before < none;
        p.hasPrevious = false;
        ++p.rollbacks;
        // The lens moved: samples from before the newest are of where it was, and a refit on them
        // would put the correction straight back.
        p.samples.erase(p.samples.begin(), p.samples.end() - kCheck);
        p.fresh = 0;
        char line[120];
        std::snprintf(line, sizeof line, "rolled back: %.1f px off the newest samples, %.1f without it", now, std::min(none, before));
        p.last.why = line;
        return true;
    }
};

// For the status line: each pair with samples, `names` naming the feed's cameras by index.
inline std::string Line(const Lenses &l, const std::vector<std::string> &names) {
    std::string out = std::string("lens fit ") + Name(l.mode);
    auto name = [&](int i) { return i >= 0 && size_t(i) < names.size() ? names[i] : std::string("?"); };
    for (const auto &[key, p] : l.pairs()) {
        if (p.samples.empty() && !p.hasApplied && p.weight <= 0) continue;
        char line[200];
        std::snprintf(line, sizeof line, "; %s/%s live %+.1f,%+.1f px, %zu samples", name(key.first).c_str(),
                      name(key.second).c_str(), p.live[0], p.live[1], p.samples.size());
        out += line;
        if (p.hasApplied) {
            std::snprintf(line, sizeof line, ", applied %+.1f,%+.1f px", p.applied[0], p.applied[1]);
            out += line;
        }
        if (!p.last.why.empty()) out += ", fit " + p.last.why;
    }
    return out;
}

}  // namespace lensfit
