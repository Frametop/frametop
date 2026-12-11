// Unit tests for pointer/driver/hands/tracking.h: when the hand controllers count hand tracking as
// running, so bursts of ft-hands frames don't move the hand roles.
// Build and run: just test-c (or g++ -std=c++17 -I. pointer/tests/handtracking-test.cpp).
#include "pointer/driver/hands/tracking.h"

#include <cstdio>
#include <initializer_list>

static int failures = 0;
#define CHECK(cond, what)                                                  \
    do {                                                                   \
        if (!(cond)) {                                                     \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, what);     \
            ++failures;                                                    \
        }                                                                  \
    } while (0)

using fthand::TrackerWatch;
using fthand::Wanted;

// Frames every `step` s from t to t + span (none when step is 0), asking every 0.05 s; how many
// times the answer changed, and the last answer in `running`.
static int Run(TrackerWatch &w, double &t, double span, double step, bool &running) {
    int changes = 0;
    double next = t;
    for (double end = t + span; t < end - 1e-9; t += 0.05) {
        if (step > 0 && t >= next - 1e-9) w.Frame(t), next = t + step;
        running = w.Running(t);
        changes += w.changed();
    }
    return changes;
}

int main() {
    bool running = false;
    {
        TrackerWatch w;
        double t = 0;
        CHECK(Run(w, t, 4.9, 0.1, running) == 0 && !running, "frames for under kUpS: not yet");
        CHECK(Run(w, t, 0.2, 0.1, running) == 1 && running, "...and running after kUpS");
        CHECK(Run(w, t, 30, 1.0, running) == 0 && running, "a frame a second (no hands in view): still running");
        CHECK(Run(w, t, 59, 0, running) == 0 && running, "no frames for under kDownS: still running");
        CHECK(Run(w, t, 1.1, 0, running) == 1 && !running, "...stopped after kDownS");
    }
    {
        // ft-hands restarting with SteamVR: two-second bursts with gaps (the 2026-12-06 log)
        TrackerWatch w;
        double t = 0;
        int changes = 0;
        for (int i = 0; i < 5; ++i) {
            changes += Run(w, t, 2, 0.05, running);
            changes += Run(w, t, 2.5, 0, running);
        }
        CHECK(changes == 0 && !running, "bursts shorter than kUpS: never running");
        changes = Run(w, t, 10, 0.05, running);
        CHECK(changes == 1 && running, "then steady: running once");
        for (int i = 0; i < 5; ++i) {
            changes += Run(w, t, 2.5, 0, running);
            changes += Run(w, t, 2, 0.05, running);
        }
        CHECK(changes == 1 && running, "gaps under kDownS while running: no change");
    }
    {
        // the headset off for a minute and back on: one stop, one start
        TrackerWatch w;
        double t = 0;
        int changes = Run(w, t, 10, 0.05, running);
        changes += Run(w, t, 70, 0, running);
        CHECK(!running, "off for 70 s: stopped");
        changes += Run(w, t, 10, 0.05, running);
        CHECK(changes == 3 && running, "on again: three changes in all");
    }
    {
        // the hand controllers through a day of the headset coming off and on: they come once, and
        // no hand role moves after that
        TrackerWatch w;
        double t = 0;
        bool connected = false;
        int moves = 0;
        for (int day = 0; day < 40; ++day) {
            for (double span : {10.0, 70.0}) {
                for (double end = t + span; t < end - 1e-9; t += 0.05) {
                    if (span < 60) w.Frame(t);
                    const bool want = Wanted(true, w.Running(t), false, connected);
                    moves += want != connected, connected = want;
                }
            }
        }
        CHECK(moves == 1 && connected, "tracking stopping and starting 40 times: connected once, and kept");
    }
    CHECK(!Wanted(true, false, false, false), "no tracking yet: no controller comes");
    CHECK(!Wanted(false, true, false, true), "hand controllers turned off: it goes");
    CHECK(!Wanted(true, true, true, true), "a real controller in the hand: it goes");
    CHECK(!Wanted(true, false, true, true) && !Wanted(true, false, false, false),
          "...and with tracking stopped it stays gone when the controller is put down");
    CHECK(Wanted(true, true, false, false), "...and is back once tracking runs");
    if (failures) return std::printf("%d failure(s)\n", failures), 1;
    std::printf("handtracking-test: ok\n");
    return 0;
}
