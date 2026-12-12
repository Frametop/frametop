// A relaxed open hand in millimetres from the palm centre. The outline
// shows the target, not a live silhouette that follows the wearer around.
#pragma once

#include "fillround.h"
#include "handcamerafit.h"
#include "label.h"

namespace handcamera {

struct FitArt {
    static constexpr int w = 1024, h = 704, cy = 410;
    static constexpr double ppm = 2000;   // pixels per metre
    std::vector<uint8_t> pixels;
    using Ink = std::array<uint8_t, 4>;
    static constexpr Ink dark{9, 18, 30, 235}, white{249, 252, 255, 255};
    static constexpr Ink blue{125, 219, 255, 245}, green{88, 242, 183, 250};

    void Text(const char *s, int size, int x, int y, Ink color) {
        label::Draw(pixels.data(), w, h, s, size, x, y, 255, color.data());
    }

    // Quadratic arcs, each row a control point and end point. The thumb
    // points inward for backs and outward for palms, as seen by the wearer.
    void Trace(int cx, bool thumbRight, bool palm, Ink ink) {
        struct Arc { int x, y, endX, endY; };
        static constexpr Arc outline[] = {
            {-26, 40, -35, 18}, {-42, 3, -44, -27},
            {-47, -39, -60, -84}, {-63, -96, -54, -97}, {-47, -98, -44, -88},
            {-38, -67, -32, -50}, {-29, -43, -28, -52},
            {-30, -71, -35, -111}, {-37, -123, -27, -124}, {-19, -125, -18, -114},
            {-15, -88, -11, -55}, {-9, -47, -8, -56},
            {-9, -88, -9, -126}, {-9, -137, 0, -137}, {9, -137, 9, -126},
            {9, -88, 10, -56}, {11, -47, 13, -55},
            {18, -87, 22, -116}, {24, -127, 33, -125}, {41, -124, 39, -113},
            {35, -80, 31, -48}, {28, -28, 34, -24},
            {39, -20, 46, -29}, {61, -50, 69, -53}, {82, -58, 80, -46},
            {79, -41, 69, -30}, {59, -17, 54, -3}, {49, 12, 36, 24},
            {24, 36, 24, 60}, {0, 65, -25, 60}
        };
        auto path = [&](int x0, int y0, const Arc *arcs, size_t count, double radius, Ink color) {
            for (size_t i = 0; i < count; ++i) {
                const Arc a = arcs[i];
                const int steps = 2 * (std::abs(a.x-x0) + std::abs(a.y-y0) +
                                       std::abs(a.endX-a.x) + std::abs(a.endY-a.y));
                for (int j = 0; j <= steps; ++j) {
                    const double t = double(j) / steps, u = 1 - t;
                    const double x = cx + (thumbRight ? 2 : -2) * (u*u*x0 + 2*u*t*a.x + t*t*a.endX);
                    const double y = cy + 2 * (u*u*y0 + 2*u*t*a.y + t*t*a.endY);
                    const int r = int(radius + 1);
                    for (int iy = int(y) - r; iy <= int(y) + r; ++iy)
                        for (int ix = int(x) - r; ix <= int(x) + r; ++ix) {
                            const double d2 = (ix-x)*(ix-x) + (iy-y)*(iy-y);
                            if (d2 > radius * radius) continue;
                            std::memcpy(&pixels[(iy*w + ix)*4], color.data(), 4);
                        }
                }
                x0 = a.endX;
                y0 = a.endY;
            }
        };
        path(-25, 60, outline, std::size(outline), 5, {5, 12, 23, 175});
        path(-25, 60, outline, std::size(outline), 2.5, ink);
        if (palm) {
            const Arc crease[] = {{-9, -17, 20, -28}}, thumb[] = {{3, -4, 10, 24}};
            path(-30, -27, crease, 1, 1.6, ink);
            path(27, -15, thumb, 1, 1.6, ink);
        } else {
            // Nails on the back give an orientation cue even without text.
            for (auto [x, y] : {std::pair{-52,-86}, {-26,-112}, {0,-125}, {30,-113}}) {
                int nx = cx + (thumbRight ? 2 : -2) * x, ny = cy + 2*y;
                ftvr::FillRound(pixels, w, h, nx-9, ny-12, nx+9, ny+12, 7, ink.data());
            }
        }
    }

    void Paint(Calibration &fit) {
        pixels.assign(w * h * 4, 0);
        const bool palm = fit.stage == Calibration::Palms;
        ftvr::FillRound(pixels, w, h, 76, 6, w-76, 108, 28, dark.data());
        if (!fit.active()) {
            const bool saved = fit.stage == Calibration::Saved;
            Text(saved ? "Hand fit saved" : "Could not save hand fit", 37, w/2, 40, white);
            Text(saved ? "You can lower your hands" : "Try again in Frametop Settings under Hands", 28, w/2, 80, blue);
            return;
        }
        Text(palm ? "2 of 2     Turn your palms toward the headset" :
                    "1 of 2     Show the backs of your hands", 36, w/2, 39, white);
        Text(palm ? "Keep your fingers relaxed and hold still" :
                    "Point your fingers up and leave small gaps", 29, w/2, 80, blue);
        for (int side : {0, 1}) {
            const auto &s = fit.current(side);
            const int cx = w/2 + (side ? 1 : -1) * int(kFitX * ppm);
            const Ink color = s.done ? green : blue;
            Trace(cx, bool(side) == palm, palm, color);
            ftvr::FillRound(pixels, w, h, cx-183, 568, cx+183, 657, 23, dark.data());
            Text(fit.hint[side] ? fit.hint[side] : "Hold still", 29, cx, 598, s.done ? green : white);
            ftvr::FillRound(pixels, w, h, cx-150, 625, cx+150, 635, 5, Ink{61, 79, 96, 255}.data());
            const int fill = s.done ? 300 : int(280 * s.progress());
            if (fill >= 10) ftvr::FillRound(pixels, w, h, cx-150, 625, cx-150+fill, 635, 5, color.data());
        }
    }
};

}  // namespace handcamera
