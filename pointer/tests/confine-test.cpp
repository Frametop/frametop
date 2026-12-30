// The 3D mouse kept on one panel (pointer/helper/confine.h; issue 149).
#include "pointer/helper/confine.h"
#include "pointer/common/vec3.h"

#include <algorithm>
#include <cstdio>

using md::Vec3;

static int failed = 0;
static void check(const char *what, bool ok) {
    failed += !ok;
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
}

// A flat panel in the room, seen from the origin: its middle, and its width and height along right and up.
struct Flat {
    Vec3 c, right, up;
    double w, h;
    int casts = 0;
    bool Uv(double yaw, double pitch, double &u, double &v) {
        ++casts;
        const Vec3 d = md::Direction(yaw, pitch), n = md::Cross(right, up);
        const double along = md::Dot(d, n);
        if (std::fabs(along) < 1e-9) return false;
        const double t = md::Dot(c, n) / along;
        if (t <= 0) return false;
        const Vec3 at = d * t - c;
        u = md::Dot(at, right) / w + 0.5, v = md::Dot(at, up) / h + 0.5;
        return u >= 0 && u <= 1 && v >= 0 && v <= 1;
    }
};

struct Mouse {
    Flat panel;
    confine::Rect rect;
    confine::Keeper keeper;
    double yaw = 0, pitch = 0, u = 0, v = 0;
    bool Move(double right, double upBy) {   // degrees
        yaw -= right, pitch = std::clamp(pitch + upBy, -89.0, 89.0);
        const auto uv = [&](double y, double p, double &a, double &b) { return panel.Uv(y, p, a, b); };
        const auto on = [&](double y, double p) { double a, b; return panel.Uv(y, p, a, b) && rect.Has(a, b); };
        const bool ok = keeper.Keep(on, uv, rect, yaw, pitch);
        if (ok) panel.Uv(yaw, pitch, u, v);
        return ok;
    }
    bool At(double x, double y, double by = 0.002) const { return std::fabs(u - x) < by && std::fabs(v - y) < by; }
};

int main() {
    const Vec3 X{1, 0, 0}, Y{0, 1, 0};
    {
        Mouse m{{{0, -0.34, -1.08}, X, Y, 0.5, 0.36}, {}, {}};   // the panel below the eye it stuck on
        m.yaw = 90;
        check("nothing known to land on it: the caller's, left alone", !m.Move(0, 0) && m.yaw == 90);
        m.yaw = 0, m.pitch = -17;
        m.panel.casts = 0;
        check("on the panel: left alone, one ray (and this test's own)", m.Move(1, 0) && m.yaw == -1 && m.pitch == -17 && m.panel.casts == 2);
        const double v = m.v;
        m.Move(80, 0);
        check("past the right edge: at it, about as high", std::fabs(m.u - 1) < 0.002 && std::fabs(m.v - v) < 0.06);
        m.Move(0, 60);
        check("...up it to the corner", m.At(1, 1));
        double least = 1;
        for (int i = 0; i < 100; ++i) m.Move(-0.5, 0), least = std::min(least, m.v);
        check("...and left from the corner, along the top, to the other side", m.u < 0.002 && least > 0.85);
        m.Move(0, -90);
        check("down the left edge to the bottom", m.At(0, 0));
        m.Move(90, 3);
        check("a flick across: the bottom right", std::fabs(m.u - 1) < 0.002 && m.v < 0.2);
        const double u = m.u;
        m.Move(-1, 0);
        check("back from an edge: at once, no slack", m.u < u - 0.02);
        m.panel.casts = 0;
        m.Move(90, 90);
        check("a corner push takes under a hundred rays", m.panel.casts < 100);
    }
    {
        Mouse m{{{0, 0, -1}, X, Y, 1.6, 0.9}, {0.1, 0.2, 0.5, 0.7}, {}};   // one window on a screen
        m.yaw = 14;   // left of its middle
        m.Move(0, 0);
        m.Move(80, 0);
        check("a window on a screen: stops at the window's edge", std::fabs(m.u - 0.5) < 0.002);
        m.Move(-160, -80);
        check("...and its corner", m.At(0.1, 0.2));
        m.rect = {0.6, 0.2, 0.9, 0.7};
        m.Move(0.1, 0);
        check("the window moved away from the pointer: it comes along", m.rect.Has(m.u, m.v, -0.01));
    }
    {
        const double a = 0.5;   // tilted 30 degrees, and rolled
        const Vec3 r = md::Normalize({std::cos(0.3), std::sin(0.3), 0}), n{0, -std::sin(a), -std::cos(a)};
        Mouse m{{{0.3, 0.4, -1.4}, r, md::Normalize(md::Cross(n, r) * -1), 1.0, 0.6}, {}, {}};
        m.panel.up = md::Normalize(md::Cross(md::Cross(r, m.panel.up), r));
        m.keeper.StartAt(std::atan2(-0.3, 1.4) * 180 / M_PI, std::atan2(0.4, 1.43) * 180 / M_PI);
        bool in = true;
        double lowU = 1, highU = 0, lowV = 1, highV = 0;
        for (int i = 0; i < 4000; ++i) {
            const double t = i * 0.05;
            in = m.Move(3 * std::cos(t * 0.37), 3 * std::sin(t * 0.53)) && in;
            lowU = std::min(lowU, m.u), highU = std::max(highU, m.u), lowV = std::min(lowV, m.v), highV = std::max(highV, m.v);
        }
        check("tilted and rolled: never off it, and every edge can be reached",
              in && lowU < 0.01 && highU > 0.99 && lowV < 0.01 && highV > 0.99);
    }
    {
        Mouse m{{{0, 0, 1.2}, {-1, 0, 0}, Y, 1, 0.6}, {}, {}};   // behind you, across 180 to -180
        m.yaw = -178;
        m.Move(0, 0);
        m.Move(4, 0);
        check("across the back: moves on", std::fabs(m.yaw + 182) < 1e-9);
        m.Move(90, 0);
        check("...to the edge there", m.u < 0.002 || m.u > 0.998);
        m.panel.c = {0, 0, -1.2}, m.panel.right = X;
        check("the panel went elsewhere: the caller's", !m.Move(0, 0));
        m.keeper.StartAt(0, 0);
        check("...which finds it again", m.Move(0, 0) && m.panel.Uv(m.yaw, m.pitch, m.u, m.v));
    }
    std::printf(failed ? "%d FAILED\n" : "all passed\n", failed);
    return failed != 0;
}
