// Unit tests for track/twins.h: two tracked hands on one real hand. Made-up hands: two tracks on the right hand
// (the 2026-12-14 flag's 29 and 33) are one, and the younger isn't published, whichever order they come in; two
// real hands crossing, two the same side further apart, and a real hand misread for a moment beside the other stay
// two; with Meta's model leading, the one it holds is the one published.
#include "../track/twins.h"

#include <cmath>
#include <cstdio>

namespace {

int failures = 0;
#define CHECK(c)                                                                         \
    do {                                                                                 \
        if (!(c)) std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c), ++failures;   \
    } while (0)

// A hand read right (log-odds of a right hand: about 59 after many readings of 0.95, 3 after the first)
TwinHand right_hand(int id, int frames, double evidence, V3 wrist) { return {id, frames, true, evidence, wrist, true}; }
TwinHand left_hand(int id, int frames, double evidence, V3 wrist) { return {id, frames, false, -evidence, wrist, true}; }

}  // namespace

int main() {
    {   // the flag: 29 and 33 on the right hand, wrists 1-5 cm apart: 33, the younger, isn't published
        const TwinHand a = right_hand(29, 400, 59, {0.002, -0.173, -0.310}), b = right_hand(33, 40, 41, {-0.013, -0.186, -0.353});
        CHECK(unpublished_twin(a, b) == 33);
        CHECK(unpublished_twin(b, a) == 33);
        const TwinHand c = right_hand(29, 400, 59, {0.078, -0.157, -0.287}), d = right_hand(33, 40, 58, {0.082, -0.161, -0.290});
        CHECK(unpublished_twin(c, d) == 33);
    }
    {   // the one tracked longer is kept, whatever its id; on a tie, the lower id
        const TwinHand a = right_hand(29, 30, 20, {0, -0.17, -0.31}), b = right_hand(33, 90, 50, {0.02, -0.17, -0.31});
        CHECK(unpublished_twin(a, b) == 29);
        CHECK(unpublished_twin(b, a) == 29);
        const TwinHand c = right_hand(33, 90, 50, {0, -0.17, -0.31}), d = right_hand(29, 90, 50, {0.02, -0.17, -0.31});
        CHECK(unpublished_twin(c, d) == 33);
        CHECK(unpublished_twin(d, c) == 33);
    }
    {   // two left hands on one: the same
        const TwinHand a = left_hand(5, 200, 59, {-0.10, -0.2, -0.35}), b = left_hand(8, 10, 30, {-0.12, -0.2, -0.36});
        CHECK(unpublished_twin(a, b) == 8);
    }
    {   // within 8 cm only
        const TwinHand a = right_hand(1, 100, 59, {0, -0.2, -0.35});
        CHECK(unpublished_twin(a, right_hand(2, 10, 30, {0.079, -0.2, -0.35})) == 2);
        CHECK(unpublished_twin(a, right_hand(2, 10, 30, {0.081, -0.2, -0.35})) == 0);
        CHECK(unpublished_twin(a, right_hand(2, 10, 30, {0, -0.2, -0.45})) == 0);
    }
    {   // two real hands crossing, wrists 2 cm apart: two hands (the pairing keeps their sides)
        const TwinHand r = right_hand(1, 300, 59, {0.01, -0.2, -0.35}), l = left_hand(2, 300, 59, {-0.01, -0.2, -0.35});
        CHECK(unpublished_twin(r, l) == 0);
        CHECK(unpublished_twin(l, r) == 0);
    }
    {   // the left hand beside the right, misread right for a few steps: its running right_score turned, its
        // evidence (still left) didn't, so it stays a hand of its own; and the reverse
        TwinHand r = right_hand(1, 300, 59, {0.03, -0.2, -0.35}), l = left_hand(2, 300, 28, {-0.02, -0.2, -0.35});
        l.right = true;
        CHECK(unpublished_twin(r, l) == 0);
        l = left_hand(2, 300, 59, {-0.02, -0.2, -0.35});
        r.evidence = 30;
        r.right = false;
        CHECK(unpublished_twin(l, r) == 0);
    }
    {   // a hand with no evidence yet either way is no twin
        const TwinHand a = right_hand(1, 100, 59, {0, -0.2, -0.35}), b = right_hand(2, 1, 0, {0.01, -0.2, -0.35});
        CHECK(unpublished_twin(a, b) == 0);
    }
    {   // a wrist that isn't a number is no twin
        const TwinHand a = right_hand(1, 100, 59, {0, -0.2, -0.35}), b = right_hand(2, 10, 30, {std::nan(""), -0.2, -0.35});
        CHECK(unpublished_twin(a, b) == 0);
    }
    {   // Meta's model leads (only its hands are published) and holds the younger: the younger is the one kept
        TwinHand a = right_hand(29, 400, 59, {0, -0.17, -0.31}), b = right_hand(33, 40, 41, {0.02, -0.17, -0.31});
        a.published = false;
        CHECK(unpublished_twin(a, b) == 29);
        CHECK(unpublished_twin(b, a) == 29);
        b.published = false;
        CHECK(unpublished_twin(a, b) == 33);
    }
    if (failures) {
        std::printf("twins_test: %d failure(s)\n", failures);
        return 1;
    }
    std::printf("twins_test: ok\n");
    return 0;
}
