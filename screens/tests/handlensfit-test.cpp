// The colour lens fit (handlensfit.h) and its file (handlensfitfile.h), on made-up measurements.
#include "../handlensfitfile.h"

#include <unistd.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>

static int failures = 0;
#define CHECK(c) \
    do { \
        if (!(c)) std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c), ++failures; \
    } while (0)
#define NEAR(a, b, tol) \
    do { \
        const double a_ = (a), b_ = (b); \
        if (!(std::fabs(a_ - b_) <= (tol))) std::printf("FAIL %s:%d: %s = %g, not %g\n", __FILE__, __LINE__, #a, a_, b_), ++failures; \
    } while (0)

using namespace lensfit;

constexpr int64_t kS = 1'000'000'000;
const V2 kLimit{6.4, 6.4};   // 0.5 degrees at a 736 px focal length

// Still hands over the picture's middle nine and three distances, each measured `truth` off with
// pixel noise.
static Sample Spot(int i, V2 truth, std::mt19937 &rng, double noise = 1.0) {
    std::normal_distribution<double> n(0, noise);
    Sample s;
    s.offset = {truth[0] + n(rng), truth[1] + n(rng)};
    s.strength = .5 + .5 * ((i * 7) % 10) / 10.;
    s.u = ((i % 3) + .5) / 3, s.v = (((i / 3) % 3) + .5) / 3;
    s.depth = (i / 9) % 3 == 0 ? .3 : (i / 9) % 3 == 1 ? .42 : .6;
    return s;
}

static void TestDue() {
    Lenses l;
    int due = 0;
    for (int i = 1; i <= 150; ++i) {
        due += l.Due(0, i * int64_t(16'666'667));
        CHECK(!l.Due(0, i * int64_t(16'666'667)));   // a repeated exposure isn't new
    }
    CHECK(due == 10);
    // the other hand counts its own
    CHECK(!l.Due(1, 5));
    l.mode = Mode::Off;
    for (int i = 0; i < 40; ++i) CHECK(!l.Due(0, 1000 + i));
}

static void TestLive() {
    Lenses l;
    CHECK(l.For(4, 0, kS).confidence == 0);
    int64_t t = kS;
    for (int i = 0; i < 60; ++i) l.Learn(4, 0, {3, -2}, .8, t += 33'333'333);
    const Prior p = l.For(4, 0, t);
    CHECK(p.confidence > .5);
    NEAR(p.offset[0], 3, .05);
    NEAR(p.offset[1], -2, .05);
    // a weak match teaches nothing
    l.Learn(4, 0, {30, 30}, .1, t += 33'333'333);
    NEAR(l.For(4, 0, t).offset[0], 3, .05);
    // another tracking camera with this lens borrows it, trusted less
    const Prior other = l.For(4, 1, t);
    CHECK(other.confidence > 0 && other.confidence < p.confidence);
    NEAR(other.offset[0], 3, .05);
    // the other lens knows nothing
    CHECK(l.For(5, 0, t).confidence == 0);
    // a minute later it's stale
    CHECK(l.For(4, 0, t + 61 * kS).confidence == 0);
    // XRService moved the lens: what was learned moves with it
    l.Rebase(4, {1, 1});
    NEAR(l.For(4, 0, t).offset[0], 4, .05);
    NEAR(l.For(4, 0, t).offset[1], -1, .05);
    // two weak matches 20 s apart are two matches' word, not twenty seconds' of them
    Lenses sparse;
    sparse.Learn(5, 0, {3, 0}, .2, kS);
    sparse.Learn(5, 0, {3, 0}, .2, 21 * kS);
    CHECK(sparse.For(5, 0, 21 * kS).confidence < .3);
    // ...and one match, the first or after a minute away, doesn't outweigh an applied fit
    Lenses fitted;
    fitted.mode = Mode::Apply;
    fitted.Restore(6, 0, {4, 0}, false, {});
    fitted.Learn(6, 0, {-3, 0}, .9, kS);
    NEAR(fitted.For(6, 0, kS).offset[0], 4, 1e-9);
}

// A hand resting in one spot for a minute, tracked 4 px off there, and a few samples elsewhere
// that show the lens is right: the resting pose is one place's word, not the fit.
static void TestRestingPose() {
    std::mt19937 rng(3);
    std::normal_distribution<double> n(0, .5);
    std::deque<Sample> s;
    auto at = [&](double u, double v, double depth, V2 truth) {
        Sample e;
        e.offset = {truth[0] + n(rng), truth[1] + n(rng)}, e.strength = .8, e.u = u, e.v = v, e.depth = depth;
        s.push_back(e);
    };
    for (int i = 0; i < 300; ++i) {
        if (i % 15 == 7) at(.5, .5, .42, {0, 0});
        else if (i % 15 == 11) at(.85, .85, .6, {0, 0});
        else at(.15, .15, .3, {4, 0});
    }
    const Fit f = Evaluate(s, {}, kLimit);
    CHECK(f.tried);
    CHECK(!f.better);
    CHECK(norm(f.offset) < 1);
    // ...and a few samples from one pose across a cell's and a distance band's edges (four groups of
    // two) aren't four places' word against three well-seen ones
    std::deque<Sample> edge;
    std::normal_distribution<double> wide(0, 1.5);
    auto put = [&](std::deque<Sample> &to, double u, double v, double depth, V2 truth, std::normal_distribution<double> &noise) {
        Sample e;
        e.offset = {truth[0] + noise(rng), truth[1] + noise(rng)}, e.strength = .8, e.u = u, e.v = v, e.depth = depth;
        to.push_back(e);
    };
    for (int i = 0; i < 120; ++i) {
        if (i % 15 == 3) put(edge, i % 2 ? .32 : .34, .33, i % 4 < 2 ? .34 : .36, {4, 0}, n);
        else put(edge, i % 3 == 0 ? .5 : i % 3 == 1 ? .15 : .85, i % 3 == 0 ? .5 : i % 3 == 1 ? .15 : .85,
                 i % 3 == 0 ? .42 : i % 3 == 1 ? .3 : .6, {0, 0}, wide);
    }
    const Fit g = Evaluate(edge, {}, kLimit);
    CHECK(g.tried);
    CHECK(!g.better);
    CHECK(norm(g.offset) < 1);
    // ...and one resting pose across a distance band's edge (two groups, many samples) isn't more
    // than three places with just enough: those count in full in each half of the fit, too
    std::deque<Sample> band;
    std::uniform_real_distribution<double> small(-.25, .25);
    const double place[3][3] = {{.5, .5, .42}, {.85, .85, .6}, {.15, .85, .42}};
    for (int i = 0; i < 120; ++i) {
        Sample e;
        e.strength = .8;
        if (i % 5 == 0) {
            const double *at = place[(i / 5) % 3];
            e.u = at[0], e.v = at[1], e.depth = at[2], e.offset = {small(rng), small(rng)};
        } else {
            e.u = .15, e.v = .15, e.depth = (i / 2) % 2 ? .351 : .349, e.offset = {4 + small(rng), small(rng)};
        }
        band.push_back(e);
    }
    const Fit b = Evaluate(band, {}, kLimit);
    CHECK(b.tried);
    CHECK(!b.better);
    CHECK(norm(b.offset) < 1);
}

static void TestEvaluate() {
    std::mt19937 rng(7);
    std::deque<Sample> s;
    for (int i = 0; i < 119; ++i) s.push_back(Spot(i, {3, -2}, rng));
    CHECK(!Evaluate(s, {}, kLimit).tried);   // too few
    s.push_back(Spot(119, {3, -2}, rng));
    const Fit f = Evaluate(s, {}, kLimit);
    CHECK(f.tried && f.better && !f.clamped);
    NEAR(f.offset[0], 3, .4);
    NEAR(f.offset[1], -2, .4);
    CHECK(f.after < f.before);
    // the same offset in use already: nothing to gain
    CHECK(!Evaluate(s, f.offset, kLimit).better);
    // all from one spot: an offset there can't be told from the hand's own error
    std::deque<Sample> one;
    for (int i = 0; i < 200; ++i) {
        Sample e = Spot(0, {3, -2}, rng);
        one.push_back(e);
    }
    const Fit lone = Evaluate(one, {}, kLimit);
    CHECK(!lone.tried && lone.why.find("spread") == 0);
    // noise around nothing: no correction is better than none
    std::deque<Sample> zero;
    for (int i = 0; i < 300; ++i) zero.push_back(Spot(i, {0, 0}, rng, 2.0));
    CHECK(!Evaluate(zero, {}, kLimit).better);
    // further off than a lens could be: held at the limit, and said so
    std::deque<Sample> far;
    for (int i = 0; i < 200; ++i) far.push_back(Spot(i, {15, 0}, rng));
    const Fit big = Evaluate(far, {}, kLimit);
    CHECK(big.clamped);
    NEAR(big.offset[0], kLimit[0], 1e-9);
}

static void TestApplyAndRollback() {
    std::mt19937 rng(11);
    Lenses l;
    // Measure: fits are tried and reported, nothing applied
    int did = 0;
    for (int i = 0; i < 200; ++i) did |= l.Add(4, 0, Spot(i, {3, -2}, rng), kLimit);
    CHECK(did == Lenses::kFitted);
    CHECK(!l.pairs().at({4, 0}).hasApplied);
    CHECK(l.pairs().at({4, 0}).last.better);
    CHECK(l.For(4, 0, kS).confidence == 0);
    // Apply: the next fit is taken, and used where nothing live is known
    l.mode = Mode::Apply;
    did = 0;
    for (int i = 0; i < 40; ++i) did |= l.Add(4, 0, Spot(i, {3, -2}, rng), kLimit);
    CHECK(did & Lenses::kChanged);
    const auto &p = l.pairs().at({4, 0});
    CHECK(p.hasApplied && p.accepted == 1);
    NEAR(p.applied[0], 3, .4);
    const Prior pr = l.For(4, 0, kS);
    NEAR(pr.confidence, .8, 1e-9);
    NEAR(pr.offset[0], p.applied[0], 1e-9);
    // a fresh live offset wins over it once it's as sure, and the lens is never less sure meanwhile
    int64_t t = kS;
    bool steady = true;
    for (int i = 0; i < 30; ++i) l.Learn(4, 0, {1, 0}, .9, t += 33'333'333), steady = steady && l.For(4, 0, t).confidence >= .8 - 1e-9;
    CHECK(steady);
    NEAR(l.For(4, 0, t).offset[0], p.applied[0], 1e-9);
    for (int i = 0; i < 40; ++i) l.Learn(4, 0, {1, 0}, .9, t += 33'333'333);
    NEAR(l.For(4, 0, t).offset[0], 1, .1);
    CHECK(l.For(4, 0, t).confidence >= .8);
    // the lens is knocked back to where its calibration has it: the applied correction makes the
    // newest samples worse than none, and goes
    did = 0;
    for (int i = 0; i < 120 && !(did & Lenses::kChanged); ++i) did |= l.Add(4, 0, Spot(i, {0, 0}, rng, .5), kLimit);
    CHECK(did & Lenses::kChanged);
    CHECK(l.pairs().at({4, 0}).rollbacks == 1);
    CHECK(!l.pairs().at({4, 0}).hasApplied);
    CHECK(l.pairs().at({4, 0}).samples.size() == kCheck);   // the old place's samples go with it
    // ...and the old correction doesn't come straight back
    for (int i = 0; i < 200; ++i) l.Add(4, 0, Spot(i, {0, 0}, rng, .5), kLimit);
    CHECK(!l.pairs().at({4, 0}).hasApplied || norm(l.pairs().at({4, 0}).applied) < 1);
    // Off: nothing is measured
    l.mode = Mode::Off;
    const size_t n = l.pairs().at({4, 0}).samples.size();
    CHECK(l.Add(4, 0, Spot(0, {3, -2}, rng), kLimit) == 0);
    CHECK(l.pairs().at({4, 0}).samples.size() == n);
    // the line names the cameras
    const std::string line = Line(l, {"slam_left", "slam_right", "upper_left", "upper_right", "passthrough_left"});
    CHECK(line.find("lens fit off") == 0 && line.find("passthrough_left/slam_left") != std::string::npos);
}

// Both colour lenses applied and measured in turn, one lens knocked back: its correction is checked
// and goes, though the other lens's samples come between (a check counted over all pairs together
// fell on the other lens every time).
static void TestTwoLensRollback() {
    std::mt19937 rng(5);
    Lenses l;
    l.mode = Mode::Apply;
    l.Restore(4, 0, {4, 0}, false, {});
    l.Restore(5, 0, {4, 0}, false, {});
    for (int i = 0; i < 150; ++i) {
        l.Add(4, 0, Spot(i, {0, 0}, rng, .5), kLimit);
        l.Add(5, 0, Spot(i, {4, 0}, rng, .5), kLimit);
    }
    CHECK(l.pairs().at({4, 0}).rollbacks == 1);
    CHECK(!l.pairs().at({4, 0}).hasApplied || norm(l.pairs().at({4, 0}).applied) < 1);
    CHECK(l.pairs().at({5, 0}).rollbacks == 0);
    NEAR(l.pairs().at({5, 0}).applied[0], 4, .6);
}

static void TestFile() {
    char dir[] = "/tmp/lensfit-XXXXXX";
    CHECK(mkdtemp(dir));
    const std::string path = std::string(dir) + "/frametop/hands/colour-lens-fit";
    CHECK(ReadFile(path, "AV61").empty());
    Saved a{"passthrough_left", "slam_left", {.004, -.0027}, {.001, 0}, true};
    Saved b{"passthrough_right", "slam_right", {-.002, .001}, {}, false};
    CHECK(WriteFile(path, "AV61", {a, b}));
    const auto back = ReadFile(path, "AV61");
    CHECK(back.size() == 2);
    if (back.size() == 2) {
        CHECK(back[0].rgb == "passthrough_left" && back[0].ir == "slam_left" && back[0].hasPrevious);
        NEAR(back[0].angle[0], .004, 1e-9);
        NEAR(back[0].previous[0], .001, 1e-9);
        CHECK(!back[1].hasPrevious);
        NEAR(back[1].angle[1], .001, 1e-9);
    }
    // another module's corrections aren't this one's
    CHECK(ReadFile(path, "AV62").empty());
    // a pair asking for more than a fit and a refresh could give is left out; the others hold
    Saved huge = a;
    huge.angle[0] = .1;
    CHECK(WriteFile(path, "AV61", {huge, b}));
    const auto kept = ReadFile(path, "AV61");
    CHECK(kept.size() == 1 && kept[0].rgb == "passthrough_right");
    // no serial, no file
    CHECK(!WriteFile(path, "", {a}));
    // an empty list removes it, and removing it again is fine
    CHECK(WriteFile(path, "AV61", {}));
    CHECK(access(path.c_str(), F_OK) != 0);
    CHECK(WriteFile(path, "AV61", {}));
    std::system(("rm -rf " + std::string(dir)).c_str());
}

int main() {
    TestDue();
    TestLive();
    TestEvaluate();
    TestRestingPose();
    TestApplyAndRollback();
    TestTwoLensRollback();
    TestFile();
    if (failures) return std::printf("%d failures\n", failures), 1;
    std::printf("handlensfit-test: ok\n");
}
