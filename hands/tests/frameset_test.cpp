// Unit tests for out-of-step upper frames joining a frame set (track/frameset.h), on made-up
// capture times.
#include "../track/frameset.h"

#include <cstdio>

namespace {

int failures = 0;
#define CHECK(c)                                                                        \
    do {                                                                                \
        if (!(c)) std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c), ++failures; \
    } while (0)

constexpr uint64_t ms = 1'000'000;

void nearest() {
    using frameset::nearest;
    // the sides at 1000.0 and 1000.4 ms; uppers 25 ms apart (40 fps), out of step
    const std::vector<frameset::Shot> shots{{7, 1020 * ms}, {6, 995 * ms}, {5, 970 * ms}};
    CHECK(nearest(shots, 1000 * ms, 1000 * ms + 400'000, 5 * ms) == 6);   // 5 ms before the set
    CHECK(nearest(shots, 1000 * ms, 1000 * ms + 400'000, 4 * ms) == 0);   // too far for 4 ms
    CHECK(nearest(shots, 1018 * ms, 1018 * ms, 5 * ms) == 7);             // the newer one is nearer
    CHECK(nearest(shots, 1008 * ms, 1008 * ms, 5 * ms) == 0);             // halfway between: neither
    CHECK(nearest({}, 1000 * ms, 1000 * ms, 5 * ms) == 0);
    // inside the set's own span counts as no gap
    CHECK(nearest({{3, 1000 * ms + 200'000}}, 1000 * ms, 1000 * ms + 400'000, 0) == 3);
    // of two within slack, the nearer, whichever side
    CHECK(nearest({{4, 997 * ms}, {5, 1002 * ms}}, 1000 * ms, 1000 * ms, 5 * ms) == 5);
}

void may_come() {
    using frameset::may_come;
    CHECK(may_come(975 * ms, 1000 * ms, 1020 * ms, 5 * ms));    // next at 1025: within 1020 + 5
    CHECK(!may_come(975 * ms, 1000 * ms, 1010 * ms, 5 * ms));   // next at 1025: too late for this set
    CHECK(!may_come(0, 1000 * ms, 1100 * ms, 5 * ms));          // one frame: no period yet
    CHECK(!may_come(800 * ms, 1000 * ms, 1300 * ms, 5 * ms));   // 200 ms apart: a stall, not a period
    CHECK(!may_come(1000 * ms, 1000 * ms, 1100 * ms, 5 * ms));
}

void meets() {
    using frameset::meets;
    CHECK(meets(1000 * ms, 1000 * ms, 1000 * ms + 400'000));
    CHECK(meets(998 * ms, 1000 * ms, 1000 * ms) && meets(1003 * ms, 1000 * ms, 1000 * ms));
    CHECK(!meets(996 * ms, 1000 * ms, 1000 * ms) && !meets(1004 * ms, 1000 * ms, 1000 * ms));
}

// How many sets 10 s of side frames at 60 fps give, with an upper frame at every STEPth
int recorded(double hz, int step, int first) {
    frameset::Pace pace{hz > 0 ? uint64_t(1e9 / hz) : 0};
    int n = 0;
    for (int i = 0; i < 600; ++i) n += pace.take(1000 * ms + uint64_t(i) * 16'666'667, i % step == first);
    return n;
}

void pace() {
    // smoother hands mode: uppers at 30 fps under sides at 60, whichever side frame they start on
    CHECK(recorded(30, 2, 0) == 300 && recorded(30, 2, 1) == 300);
    CHECK(recorded(10, 2, 0) == 100 && recorded(10, 2, 1) == 100);
    CHECK(recorded(0, 2, 1) == 300);
    CHECK(recorded(30, 1, 0) == 300 && recorded(0, 1, 0) == 600);   // all four at 60
    CHECK(recorded(30, 1000, 999) == 0);                            // the uppers never meet: nothing
}

}  // namespace

int main() {
    nearest();
    may_come();
    meets();
    pace();
    if (failures) return 1;
    std::printf("frameset_test: ok\n");
    return 0;
}
