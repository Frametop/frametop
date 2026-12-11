// padpill.h: the gamepad pill sits centred over its panel, or beside a grab bar that is there.
//
//   g++ -std=c++17 -Iscreens screens/tests/padpill-test.cpp
#include "padpill.h"

#include <cstdio>

static int failures = 0;
#define CHECK(cond)                                                                \
    do {                                                                           \
        if (!(cond)) std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond), ++failures; \
    } while (0)

static bool Near(double a, double b) { return std::fabs(a - b) < 1e-9; }

int main() {
    using padpill::Along;
    // a pill 0.4 m wide from 0.51 to 0.55 over the panel's middle
    const auto at = [](const std::vector<barside::Box> &bars) { return Along(0.2, 0.51, 0.55, 0.01, bars); };
    CHECK(Near(at({}), 0));
    // its own bar along the bottom, or one well above it: centred
    CHECK(Near(at({{-0.1, 0.1, -0.56, -0.5}}), 0));
    CHECK(Near(at({{-0.1, 0.1, 0.6, 0.65}}), 0));
    // the bar of a panel tiled above, in the gap: beside it, with room between
    CHECK(Near(at({{-0.1, 0.1, 0.54, 0.6}}), 0.31));
    // ...one off to a side: past its nearer end
    CHECK(Near(at({{0.05, 0.25, 0.54, 0.6}}), -0.16));
    // two of them: clear of both
    CHECK(Near(at({{-0.1, 0.1, 0.54, 0.6}, {0.15, 0.3, 0.54, 0.6}}), -0.31));
    // close above it counts too
    CHECK(Near(at({{-0.1, 0.1, 0.555, 0.6}}), 0.31));
    if (!failures) std::printf("padpill-test: ok\n");
    return failures ? 1 : 0;
}
