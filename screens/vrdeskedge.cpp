// A desktop screen held by an edge changes its resolution (user, 2026-11-27: "desktops can be resized
// using the drag bars on the left right and top which will actually adjust the display resolution.
// This should only be for Frametop desktops"). The left or right edge gives it more or fewer pixels
// across, the top or bottom more or fewer down, at the density it has, so text stays the size it was.
// A corner still scales the whole screen, its aspect kept (ResizeScreen), and a remote display's edge
// does too: the PC sets its resolution.
//   While the edge moves the panel stretches to that many pixels (vr.cpp's Stretch); let go, KWin's
// output gets them and the layout keeps them (`ft-layout screen-size`, layout/ft_screensize.py), and
// the stretch ends when a picture of that size comes (ft_vr_screen_present).
#include "vrpanel.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace ftvr {
namespace {
// (ft-screens' compositor takes 320 x 200 to 16384 square; a desktop narrower than this is no use, and
// a wider one than SteamVR's overlays like)
constexpr int kMinW = 640, kMinH = 400, kMaxW = 7680, kMaxH = 4320;
}  // namespace

bool DesktopEdge(const Screen &s, int sx, int sy) {
    return s.Desktop() && !s.resolutionLocked && s.glueTo < 0 && (sx == 0) != (sy == 0);
}

void ResizeDesktopEdge(Screen &s, double hx, double hy, double grabX, double grabY, int sx, int sy) {
    s.keepX = -sx, s.keepY = -sy;   // the opposite edge stays put
    if (s.width <= 0 || s.height <= 0 || s.metres <= 0) return;
    if (s.stretchW <= 0) s.mpp = s.metres / s.width;   // its density now (a stretch still waiting keeps its own)
    // (and kMinWidth to 12 m wide at that density)
    const int minW = std::max(kMinW, int(std::ceil(kMinWidth / s.mpp / 2)) * 2);
    const int maxW = std::max(minW, std::min(kMaxW, int(12.0 / s.mpp) & ~1));
    const int nowW = s.stretchW > 0 ? s.stretchW : s.width, nowH = s.stretchW > 0 ? s.stretchH : s.height;
    const int w = sx ? std::clamp(int(std::lround((sx * (hx - grabX) + s.metres / 2) / s.mpp)), minW, maxW) & ~1 : nowW;
    const int h = sy ? std::clamp(int(std::lround((sy * (hy - grabY) + s.heightMetres() / 2) / s.mpp)), kMinH, kMaxH) & ~1 : nowH;
    if (w == nowW && h == nowH) return;
    Stretch(s, w, h);
}

void SendDesktopSize(const Screen &s) {
    char m[16];
    std::snprintf(m, sizeof m, "%.4f", s.metres);
    const int n = ScreenIndexOf(s) + 1;
    RunLayout({"screen-size", std::to_string(n), std::to_string(s.stretchW) + "x" + std::to_string(s.stretchH), m});
    std::printf("screen %d: its resolution to %dx%d, %.3f m wide\n", n, s.stretchW, s.stretchH, s.metres);
}

}  // namespace ftvr
