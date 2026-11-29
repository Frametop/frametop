// One view's distance, held to the two views' it follows.
//
// With two cameras on a hand its distance is triangulated; with one it comes from the hand's size
// in the image, which can be a tenth or more off. A hand that loses a view (it nears the edge of a
// camera's image, or the other hand covers it) would step toward or away from the head by
// centimetres, and step back when the view returns. So when the second view goes, the one-view
// points are scaled about their camera to put the palm where it was heading, and that scale is
// let go over a few seconds: the size-based distance's error changes with the pose, so a scale
// from a while ago says little.
#pragma once

#include "geom.h"

#include <algorithm>
#include <cmath>

namespace skel {

struct MonoDepth {      // per hand
    double ratio = 1;   // what one view's distances from its camera are multiplied by
    int views = 0;      // the frame before's
};

// For each frame of a hand, before it is fitted. pts: the measured landmarks, scaled in place
// while one camera sees the hand; cam: that camera's centre; was: where the palm (kPalmIds'
// mean) was heading from the frame before, or null for a hand not tracked then; dt: s since that
// frame; hold_s: how long a scale lasts (it fades toward 1 with this time constant).
inline void hold_depth(MonoDepth &m, V3 pts[21], int nviews, V3 cam, const V3 *was, double dt, double hold_s) {
    if (nviews != 1 || !was) {
        m.ratio = 1, m.views = nviews;
        return;
    }
    if (m.views >= 2) {
        V3 palm{};
        for (int k : {0, 1, 5, 9, 13, 17}) palm = palm + pts[k] * (1.0 / 6);
        const double measured = norm(palm - cam);
        // a hand's one-view distance isn't off by more than a third: past that something else is wrong
        m.ratio = measured > 0.05 ? std::clamp(norm(*was - cam) / measured, 0.75, 1.33) : 1;
    } else {
        m.ratio = 1 + (m.ratio - 1) * std::exp(-std::max(dt, 0.0) / hold_s);
    }
    m.views = 1;
    for (int i = 0; i < 21; ++i) pts[i] = cam + (pts[i] - cam) * m.ratio;
}

}   // namespace skel
