// Unit tests for track/hidden.h: a hand lost behind another is looked for around that one, wherever it goes, until
// it's back, the other goes too, or 5 s pass. One lost out in the open isn't.
#include "../track/hidden.h"

#include <cstdio>

namespace {

int failures = 0;
#define CHECK(c)                                                                         \
    do {                                                                                 \
        if (!(c)) std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c), ++failures;   \
    } while (0)

constexpr int64_t kMs = 1'000'000;
using Hands = std::vector<HiddenHand::Seen>;

HiddenHand::Seen at(int id, double x) { return {id, V3{x, 0, -0.4}}; }

}  // namespace

int main() {
    {   // nothing lost: nothing to look around
        HiddenHand h;
        CHECK(!h.around({at(1, 0)}, 0));
    }
    {   // lost behind hand 1: looked for around it, where it is now
        HiddenHand h;
        h.lost(V3{0.05, 0, -0.4}, {at(1, 0)}, 0);
        const Hands moved{at(1, 0.3)};
        const HiddenHand::Seen *c = h.around(moved, 500 * kMs);
        CHECK(c && c->id == 1 && c->palm[0] == 0.3);
    }
    {   // lost out in the open, or with no hand tracked: not hidden
        HiddenHand h;
        h.lost(V3{0.4, 0, -0.4}, {at(1, 0)}, 0);
        CHECK(!h.around({at(1, 0)}, 0));
        h.lost(V3{0, 0, -0.4}, {}, 0);
        CHECK(!h.around({at(1, 0)}, 0));
    }
    {   // of two near, the nearer is the one covering it
        HiddenHand h;
        h.lost(V3{0.05, 0, -0.4}, {at(1, 0.15), at(2, 0.06)}, 0);
        CHECK(h.around({at(2, 0.06)}, 0));
    }
    {   // it's back: done, also when one goes again later
        HiddenHand h;
        h.lost(V3{0.05, 0, -0.4}, {at(1, 0)}, 0);
        CHECK(!h.around({at(1, 0), at(3, 0.2)}, 100 * kMs));
        CHECK(!h.around({at(1, 0)}, 200 * kMs));
    }
    {   // the covering hand is gone, or another is tracked in its place: done
        HiddenHand h;
        h.lost(V3{0.05, 0, -0.4}, {at(1, 0)}, 0);
        CHECK(!h.around({}, 100 * kMs));
        CHECK(!h.around({at(1, 0)}, 200 * kMs));
        h.lost(V3{0.05, 0, -0.4}, {at(1, 0)}, 300 * kMs);
        CHECK(!h.around({at(4, 0)}, 400 * kMs));
    }
    {   // for 5 s after it was last seen lost
        HiddenHand h;
        h.lost(V3{0.05, 0, -0.4}, {at(1, 0)}, 0);
        CHECK(h.around({at(1, 0)}, 5000 * kMs));
        CHECK(!h.around({at(1, 0)}, 5001 * kMs));
    }
    if (!failures) std::printf("hidden: all passed\n");
    return failures ? 1 : 0;
}
