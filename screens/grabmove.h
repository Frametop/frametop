// How wide and how curved a panel is on its way to a new place (vr.cpp's GrabMove: "grab that", the front
// slot, a throw), and what it's left with when something else takes it or sets its curve before it's there.
// Pure, so screens/tests/handinput_test.cpp checks it without OpenVR; vr.cpp applies it to the overlay.
#pragma once

#include <algorithm>

namespace grabmove {

// A panel's width, and its curve's radius (m; 0: flat).
struct Look {
    double width = 1, curve = 0;
};

// The radius of a panel `width` wide that ends up `away` m from the eyes. Flat stays flat; a curved one has
// the radius set by hand (`set`, 0: none), or goes round the eyes, bending at most maxArc (radians).
inline double Radius(double curve, double set, double away, double width, double maxArc) {
    if (curve <= 0) return 0;
    return set > 0 ? set : std::max({0.5, away, width / maxArc});
}

// The radius t (0..1) of the way from a to b: how far round it bends (width over radius) goes evenly, so a
// flat panel pulled in bends on its way and not all at once.
inline double BlendCurve(const Look &a, const Look &b, double t) {
    if (t >= 1) return b.curve;
    const double from = a.curve > 0 ? a.width / a.curve : 0, to = b.curve > 0 ? b.width / b.curve : 0;
    const double arc = from + (to - from) * t;
    return arc > 1e-4 ? (a.width + (b.width - a.width) * t) / arc : 0;
}

class Change {
  public:
    Change() = default;
    Change(const Look &from, const Look &to) : from_(from), to_(to), bends_(from.curve != to.curve) {}

    // t of the way there, into *now: only what changes, so a width or a curve it doesn't change stays as
    // something else set it meanwhile. False: nothing does.
    bool At(double t, Look *now) const {
        if (Sizes()) now->width = from_.width + (to_.width - from_.width) * t;
        if (bends_) now->curve = BlendCurve(from_, to_, t);
        return Sizes() || bends_;
    }
    // What it has once it's there, its width or its curve now being this.
    double EndWidth(double width) const { return Sizes() ? to_.width : width; }
    double EndCurve(double curve) const { return bends_ ? to_.curve : curve; }

    // Something else has the panel, or is about to read or set its curve: *curve is the one it was going
    // to, not one halfway, and it's no longer this move's. False: it wasn't.
    bool Settle(double *curve) {
        if (!bends_) return false;
        *curve = to_.curve, bends_ = false;
        return true;
    }

  private:
    bool Sizes() const { return from_.width != to_.width; }
    Look from_, to_;
    bool bends_ = false;
};

}  // namespace grabmove
