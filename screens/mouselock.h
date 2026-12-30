// Whether a game on the locked panel holds the mouse (mouse_lock, vrmouselock.cpp; issue 149).
//
// A flat game that looks round with the mouse locks the pointer (Wayland's pointer constraints; Xwayland does
// it for a window that hides the cursor and grabs or warps it). KWin then keeps its cursor still and passes on
// only relative motion, and the seat ft-screens drives KWin with has none: it says where the laser is, and
// KWin 6.6 gives an absolute motion a delta of 0. So the game got no mouse at all. While it holds the mouse,
// the input relay sends the mouse's own motion through KWin's EIS instead (input/kwin_ei.py's motion).
//
// No KWin interface says a window holds the pointer, and a hidden cursor doesn't (a game that draws its own
// hides KWin's and holds nothing). What does: the pointer was moved and KWin's cursor stayed where it was.
// ft-floatd's KWin script reports the cursor's moves while a panel is locked (at most every 50 ms, and once a
// second with none, so silence isn't taken for a still cursor), and any move of it ends the hold: relative
// motion moves the cursor again as soon as the game lets go.
//
// Header only, no OpenVR: screens/tests/mouselock-test.cpp.
#pragma once

#include <cmath>
#include <cstdint>

namespace mouselock {

inline constexpr double kMovedPx = 24;        // this far on the panel...
inline constexpr int64_t kNoAnswerMs = 200;   // ...and this long, with KWin's cursor still: held
inline constexpr int64_t kPauseMs = 80;       // (a rest this long starts that over: motion comes each frame)
inline constexpr int64_t kReportsMs = 3000;   // no report for this long: ft-floatd or its script has gone
inline constexpr double kEdge = 0.005;        // of the window's size: this near its edge is at it (past the helper's kConfineInset)

// v, taken to the last pixel's middle when it's within `near` of an edge of low..high (or past it).
inline double ToEdge(double v, double low, double high, double near) {
    if (high - low < 1) return v;
    return v < low + near ? low + 0.5 : v > high - near ? high - 0.5 : v;
}

class Capture {
public:
    void Reset() { *this = Capture(); }
    // ft-floatd's report: KWin's cursor moved since the last one, or it didn't.
    void Report(bool moved, int64_t now) {
        reported_ = true, reportAt_ = now;
        if (moved) held_ = false, px_ = 0;
    }
    // The laser went to x, y on the panel, and KWin was told so.
    void Motion(double x, double y, int64_t now) {
        const double d = at_ ? std::hypot(x - x_, y - y_) : 0;
        at_ = true, x_ = x, y_ = y;
        if (d <= 0) return;
        if (px_ == 0 || now - motionAt_ > kPauseMs) since_ = now, px_ = 0;
        motionAt_ = now, px_ += d;
        if (Reported(now) && px_ >= kMovedPx && now - since_ >= kNoAnswerMs) held_ = true;
    }
    bool Held(int64_t now) const { return held_ && Reported(now); }

private:
    bool Reported(int64_t now) const { return reported_ && now - reportAt_ < kReportsMs; }
    bool reported_ = false, held_ = false, at_ = false;
    int64_t reportAt_ = 0, since_ = 0, motionAt_ = 0;
    double x_ = 0, y_ = 0, px_ = 0;
};

}  // namespace mouselock
