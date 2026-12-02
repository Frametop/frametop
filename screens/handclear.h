// A hand's pinch out past a panel's edge (its border band, a corner, the resize tab, the bar: handinput's
// GrabZone) with another panel near: bandclear.h's rule, for hands. Those zones reach 6 cm past the edge,
// so with two panels close a pinch on one's content at its edge moved or resized the other (user,
// 2026-11-30: "make it a priority that we can click on displays, even if there are two displays that are
// close together").
//   Each panel has a claim on the spot: on the panel, strongest; on its bar past the edge, next; else by
// how far past its edge the spot is. A pinch out past a panel's edge isn't that panel's where another
// panel, level with the spot, has the stronger claim: over that panel it's that panel's own, in a gap
// between two the nearer one's, and a bar hanging in the gap keeps what isn't over the other panel.
#pragma once
#include "handinput.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace handinput {

// Negative on the panel (by how far in), 0 on its bar, else how far past its edges.
inline double Claim(const Panel &p, const Hit &h) {
    const double ou = std::fabs(h.u) - p.width / 2, ov = std::fabs(h.v) - p.height / 2;
    if (ou <= 0 && ov <= 0) return std::max(ou, ov);
    for (const Spot &s : p.controls)
        if (s.kind == Control::Bar && std::fabs(h.u - s.u) <= s.hw && std::fabs(h.v - s.v) <= s.hh) return 0;
    return std::hypot(std::max(ou, 0.0), std::max(ov, 0.0));
}

// Whether the spot `pt` (in the room), out past p's edges, is another panel's: one within `depth` of the
// spot (as a grab zone's own depth) has the stronger claim. Never on p itself.
template <class Point>
bool OthersGround(const std::vector<Panel> &panels, const Panel &p, const Point pt[3], double depth) {
    const double own = Claim(p, Locate(p, pt));
    if (own < 0) return false;
    for (const Panel &q : panels) {
        if (&q == &p || q.held) continue;
        const Hit h = Locate(q, pt);
        if (std::fabs(h.d) <= depth && Claim(q, h) < own) return true;
    }
    return false;
}

// The panel whose content the spot `pt`, off p, is on (`back` < its d <= `front`, the touch zone: the
// nearest): a pinch-click there is that one's, though the hand hovered p (two panels level and close, its
// nearest by a hair). Null when the spot is on p or on no other panel's content; one a laser carries never
// takes it (it's moving under the hand).
template <class Point>
const Panel *ContentUnder(const std::vector<Panel> &panels, const Panel &p, const Point pt[3], double back, double front) {
    if (Claim(p, Locate(p, pt)) < 0) return nullptr;
    const Panel *best = nullptr;
    double key = 1e9;
    for (const Panel &q : panels) {
        if (&q == &p || q.held) continue;
        const Hit h = Locate(q, pt);
        if (h.d > back && h.d <= front && std::fabs(h.d) < key && Claim(q, h) < 0) key = std::fabs(h.d), best = &q;
    }
    return best;
}

}  // namespace handinput
