// Two tracks on one hand. Exercise the same order as ft-hands, including PubGate's stereo history.
#include "../track/pubgate.h"
#include "../track/twins.h"

#include <cmath>
#include <cstdio>

namespace {

int failures = 0;
#define CHECK(c)                                                                         \
    do {                                                                                 \
        if (!(c)) std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c), ++failures;   \
    } while (0)

struct Hand {
    int id, frames;
    double right_score, side_evidence;
    V3 pts[21]{}, smooth[21]{};
    int nviews = 2;
    double scale = 1.0;
    struct {
        bool valid = false;
        V3 pts[21]{};
    } fit{};

    Hand(int id, int frames, bool right, V3 wrist)
        : id(id), frames(frames), right_score(right ? 0.98 : 0.02), side_evidence(right ? 41 : -41) {
        for (int i = 0; i < 21; ++i) pts[i] = smooth[i] = wrist;
    }
};

using Hands = std::vector<const Hand *>;

void SameWrist() {
    // The two tracks in the 2026-12-14 flag, then a real left hand found beside them.
    Hand a(29, 400, true, {0.002, -0.173, -0.310}), b(33, 40, true, {-0.013, -0.186, -0.353});
    Hand l(34, 5, false, {-0.01, -0.17, -0.31});
    Hands out;
    CHECK(add_distinct_hand(out, &b) == 0);
    CHECK(add_distinct_hand(out, &l) == 0);
    CHECK(add_distinct_hand(out, &a) == b.id);
    CHECK((out == Hands{&a, &l}));
    CHECK(add_distinct_hand(out, &b) == b.id);
    b.frames = a.frames;
    CHECK(add_distinct_hand(out, &b) == b.id);
    ++b.frames;
    CHECK(add_distinct_hand(out, &b) == a.id);
    CHECK((out == Hands{&b, &l}));
}

void Crossing() {
    Hand a(1, 20, false, {0, -0.2, -0.35}), b(2, 30, false, {0.079, -0.2, -0.35});
    CHECK(same_hand_twice(a, b));
    b.pts[0][0] = 0.081;
    CHECK(!same_hand_twice(a, b));
    b.pts[0][0] = std::nan("");
    CHECK(!same_hand_twice(a, b));
    b.pts[0][0] = 0.01;
    b.side_evidence = 0;
    CHECK(!same_hand_twice(a, b));
    b.side_evidence = 30;   // a right hand briefly misread left
    CHECK(!same_hand_twice(a, b));
    a.side_evidence = 30;   // even two scores that disagree with their evidence
    CHECK(!same_hand_twice(a, b));
    a.side_evidence = -30;
    b.right_score = 0.99;   // two real hands crossing
    CHECK(!same_hand_twice(a, b));
}

void Handover() {
    Hand a(29, 400, true, {0, -0.2, -0.35}), b(33, 40, true, {0.04, -0.2, -0.35});
    PubGate gate;
    auto frame = [&](int ms) {
        Hands out;
        for (const Hand *h : gate.filter(Hands{&a, &b}, ms * 1'000'000LL)) add_distinct_hand(out, h);
        return out;
    };
    a.nviews = 1;   // the older track has never been seen in stereo
    CHECK(frame(0).empty());
    CHECK(frame(120) == Hands{&b});
    a.nviews = 2;
    CHECK(frame(140) == Hands{&a});
    b.nviews = 1;
    a.scale = 1.6;   // rejected as a bad fit. The other still has its stereo history.
    CHECK(frame(160) == Hands{&b});
}

}  // namespace

int main() {
    SameWrist();
    Crossing();
    Handover();
    std::printf("twins_test: %d failure(s)\n", failures);
    return failures != 0;
}
