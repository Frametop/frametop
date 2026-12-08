// keep_points (track/questhands.h): the grace period a hand Meta's model leads gets through doubtful runs; and
// publish_hand: while the model leads, only its hands are published.
//   build/questhands-test
#include "../track/questhands.h"

#include <cstdio>

static int failures = 0;
#define CHECK(c, ...)                                                                \
    do {                                                                             \
        if (!(c)) std::printf("FAIL %s:%d: ", __FILE__, __LINE__), std::printf(__VA_ARGS__), std::printf("\n"), ++failures; \
    } while (0)

int main() {
    {   // a led hand keeps its points through GRACE doubtful runs in a row, then goes back
        int doubted = 0;
        CHECK(keep_points(false, true, true, 2, doubted) && doubted == 1, "first doubtful run");
        CHECK(keep_points(false, true, true, 2, doubted) && doubted == 2, "second doubtful run");
        CHECK(!keep_points(false, true, true, 2, doubted) && doubted == 0, "a third in a row hands it back");
    }
    {   // a sure run starts the count again
        int doubted = 0;
        keep_points(false, true, true, 2, doubted);
        keep_points(false, true, true, 2, doubted);
        CHECK(keep_points(true, true, true, 2, doubted) && doubted == 0, "a sure run resets the count");
        CHECK(keep_points(false, true, true, 2, doubted) && doubted == 1, "doubtful again after a sure run");
    }
    {   // no grace for a hand the model says is gone, or one it didn't lead, or with grace 0
        int doubted = 0;
        CHECK(!keep_points(false, false, true, 2, doubted), "existence below Meta's gate");
        CHECK(!keep_points(false, true, false, 2, doubted), "a hand it didn't lead (a takeover's first run)");
        CHECK(!keep_points(false, true, true, 0, doubted), "grace 0: unsure is unsure");
        CHECK(keep_points(true, true, false, 2, doubted), "a sure run is used whether or not it led");
    }
    {   // publish_hand: Frametop's own hands while the model leads only with the fallback
        CHECK(publish_hand(true, true, false), "a hand the model has goes out");
        CHECK(!publish_hand(true, false, false), "one it let go of (or hasn't taken yet) is held back");
        CHECK(publish_hand(true, false, true), "HANDS_QUEST_FALLBACK=1 publishes it from Frametop's models");
        CHECK(publish_hand(false, false, false), "HANDS_ENGINE=frametop: every hand goes out");
    }
    if (failures) return std::printf("%d failures\n", failures), 1;
    std::printf("questhands: ok\n");
    return 0;
}
