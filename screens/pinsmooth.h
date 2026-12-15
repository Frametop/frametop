// A shared frame for head pins. Blend the pose once per display tick so the surface,
// controls and hit tests agree. A deliberate turn must never leave the panel far behind.
#pragma once

#include "grabthat.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace pinsmooth {
using Mat = grabthat::Mat;

struct Follow {
    Mat pose{};
    int64_t last = -1;

    void Reset() { last = -1; }

    Mat Step(const Mat &head, int64_t now, double ms) {
        const int64_t dt = now - last;
        const bool snap = last < 0 || dt < 0 || dt > 100 || ms <= 0;
        last = now;
        if (snap) return pose = head;

        // trace(pose.R^T * head.R) = 1 + 2 cos(angle). Reset across a tracking jump.
        double trace = 0, dist2 = 0;
        for (int i = 0; i < 3; ++i) {
            const double d = head.m[i][3] - pose.m[i][3];
            dist2 += d * d;
            for (int j = 0; j < 3; ++j) trace += pose.m[i][j] * head.m[i][j];
        }
        const double angle = std::acos(std::clamp((trace - 1) / 2, -1.0, 1.0));
        const double dist = std::sqrt(dist2);
        if (angle > M_PI / 6 || dist > 0.25) return pose = head;
        // Exponential smoothing at any refresh rate. Shorten the delay when moving
        // quickly, keeping the remaining error within 2.5 degrees and 3 cm.
        const double limit = std::max({1.0, angle / (2.5 * M_PI / 180), dist / 0.03});
        const double keep = std::min(std::exp(-dt / ms), 1 / limit);
        return pose = grabthat::Blend(pose, head, 1 - keep);
    }
};

inline bool Moved(const Mat &a, const Mat &b) {
    // All axes matter for full head motion, including pure height, pitch and roll.
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 4; ++j)
            if (std::fabs(a.m[i][j] - b.m[i][j]) >= (j == 3 ? 2e-4 : 5e-5)) return true;
    return false;
}
} // namespace pinsmooth
