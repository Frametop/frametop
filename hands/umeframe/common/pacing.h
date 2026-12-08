// Pacing: how evenly something ticks (packets sent or received, camera captures, SteamVR frames). Keeps the average
// gap and counts hitches: gaps over 1.5x the usual one, which read as choppy motion even at a good average rate.
#pragma once

#include <algorithm>
#include <cstdio>
#include <string>

namespace fht {

struct Pacing {
    double usual_ms = 0;  // slow-moving typical gap (median-ish: hitches barely move it)
    double sum_ms = 0, max_ms = 0;
    int n = 0, hitches = 0;

    void add(double gap_ms) {
        if (gap_ms <= 0 || gap_ms > 1000) return;  // clock jump or a pause, not pacing
        if (usual_ms <= 0) usual_ms = gap_ms;
        if (usual_ms > 0 && gap_ms > 1.5 * usual_ms) ++hitches;
        usual_ms += (gap_ms < usual_ms ? 0.05 : 0.01) * (gap_ms - usual_ms);  // leans to the short, regular gaps
        sum_ms += gap_ms;
        max_ms = std::max(max_ms, gap_ms);
        ++n;
    }
    // "33.4 ms avg (usual 33.3), 41 max, 2 hitches" and reset; empty if nothing came.
    std::string take() {
        if (n == 0) return {};
        char b[128];
        std::snprintf(b, sizeof b, "%.1f ms avg (usual %.1f), %.0f max, %d hitch%s", sum_ms / n, usual_ms, max_ms,
                      hitches, hitches == 1 ? "" : "es");
        sum_ms = max_ms = 0;
        n = hitches = 0;
        return b;
    }
};

}  // namespace fht
