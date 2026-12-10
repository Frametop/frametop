// Unit tests for track/stacked.h: two tracked hands on one real hand. Made-up hands, 30 frames a second: one that
// stays on another is dropped, the more doubtful of the two or the younger; hands that only touch or pass are kept.
#include "../track/stacked.h"

#include <cstdio>

namespace {

int failures = 0;
#define CHECK(c)                                                                         \
    do {                                                                                 \
        if (!(c)) std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c), ++failures;   \
    } while (0)

constexpr int64_t kFrame = 33'333'333;   // 30 Hz

struct Made {
    V3 pts[21]{};
    StackedHands::Hand hand;
    Made(int id, double x, int frames = 100, double doubt = 0.005) {
        for (int k = 0; k < 21; ++k) pts[k] = V3{x + 0.004 * k, 0.01 * (k % 5), -0.4};
        hand = {id, pts, frames, doubt};
    }
};

// N frames of these hands, from T: the ids dropped, and T moved on.
std::vector<int> run(StackedHands &s, int64_t &t, int n, const std::vector<const Made *> &hands) {
    std::vector<int> out;
    for (int i = 0; i < n; ++i, t += kFrame) {
        std::vector<StackedHands::Hand> hs;
        for (const Made *m : hands) hs.push_back({m->hand.id, m->pts, m->hand.frames, m->hand.doubt});
        for (int id : s.step(hs, t)) out.push_back(id);
        if (!out.empty()) return out;
    }
    return out;
}

using Ids = std::vector<int>;

}  // namespace

int main() {
    {   // two hands apart, and two side by side, stay
        StackedHands s;
        int64_t t = 0;
        Made a(1, 0), b(2, 0.3), c(2, 0.03);
        CHECK(run(s, t, 60, {&a, &b}).empty());
        CHECK(run(s, t, 60, {&a, &c}).empty());
    }
    {   // one hand passing over another, over in a tenth of a second, and again: never long enough
        StackedHands s;
        int64_t t = 0;
        Made a(1, 0), on(2, 0.005), off(2, 0.1);
        for (int i = 0; i < 5; ++i) {
            CHECK(run(s, t, 3, {&a, &on}).empty());
            CHECK(run(s, t, 1, {&a, &off}).empty());
        }
    }
    {   // one that isn't led for a step in between starts over
        StackedHands s;
        int64_t t = 0;
        Made a(1, 0), on(2, 0.005);
        CHECK(run(s, t, 3, {&a, &on}).empty());
        CHECK(run(s, t, 1, {&a}).empty());
        CHECK(run(s, t, 4, {&a, &on}).empty());
    }
    {   // stacked: the younger goes, whichever order they come in and whichever is older
        Made old1(1, 0, 900), young2(2, 0.004, 50), young1(1, 0, 50), old2(2, 0.004, 900);
        int64_t t = 0;
        StackedHands s, s2, s3;
        CHECK((run(s, t, 10, {&old1, &young2}) == Ids{2}));
        CHECK((run(s2, t, 10, {&old2, &young1}) == Ids{1}));
        CHECK((run(s3, t, 10, {&young2, &old1}) == Ids{2}));
    }
    {   // the model's doubt outweighs age
        Made sure(2, 0, 50, 0.004), doubtful(1, 0.004, 900, 0.009);
        int64_t t = 0;
        StackedHands s;
        CHECK((run(s, t, 10, {&sure, &doubtful}) == Ids{1}));
    }
    {   // no sooner than 150 ms
        Made a(1, 0, 900), b(2, 0.004, 50);
        int64_t t = 0;
        StackedHands s;
        CHECK(run(s, t, 5, {&a, &b}).empty());
        CHECK((run(s, t, 1, {&a, &b}) == Ids{2}));
    }
    {   // three on one hand: one is left, after which it's quiet
        Made a(1, 0, 900), b(2, 0.004, 50), c(3, 0.002, 40);
        int64_t t = 0;
        StackedHands s;
        std::vector<StackedHands::Hand> hs{a.hand, b.hand, c.hand};
        Ids out;
        for (int i = 0; i < 30 && out.empty(); ++i, t += kFrame) out = s.step(hs, t);
        CHECK((out == Ids{2, 3}));
        CHECK(run(s, t, 30, {&a}).empty());
    }
    if (!failures) std::printf("stacked: all passed\n");
    return failures ? 1 : 0;
}
