// The camera hands without cameras (ft-handview --snapshot): a made-up camera at the head, looking
// where it looks, its picture as bright as a hand all over, with a line every centimetre at the
// hands' 47 cm. That's the edge's worst case: the key keeps everything, as it does over a desk, so
// what shows is where the tracked hand alone ends the picture (Params::grow, Params::soft), and
// the lines tell how far past the hand that is. --colour makes it a colour camera's picture
// instead (Y and Cb,Cr planes): skin's colour, redder to the right and bluer downward, so a
// snapshot shows the shader's colours without the colour module.
//
// `Gpu` is ft-handview's GPU part, as in handcamerafeed.h.
#pragma once

#include "handcamera.h"

namespace handcamera {

struct Demo {
    Use use[kUses];

    template <class Gpu>
    void Make(Gpu &gpu, bool colour = false) {
        constexpr int w = 1280, h = 960;
        constexpr float f = 600;                 // px per radian: 0.78 mm a pixel at 47 cm
        constexpr int line = 13;                 // so about a centimetre
        std::vector<uint8_t> px(size_t(w) * h);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) px[size_t(y) * w + x] = x % line == 0 || y % line == 0 ? 105 : 158;
        Use &u = use[0];
        u.ok = true, u.tex = gpu.CamTexture(w, h);
        gpu.Upload(u.tex, w, 0, h, px.data());
        if (colour) {
            std::vector<uint8_t> uv(size_t(w / 2) * (h / 2) * 2);
            for (int y = 0; y < h / 2; ++y)
                for (int x = 0; x < w / 2; ++x) {
                    uv[(size_t(y) * (w / 2) + x) * 2] = uint8_t(100 + 16 * y / (h / 2));       // Cb
                    uv[(size_t(y) * (w / 2) + x) * 2 + 1] = uint8_t(142 + 18 * x / (w / 2));   // Cr
                }
            u.colour = true, u.tex2 = gpu.CamTexture2(w / 2, h / 2);
            gpu.Upload2(u.tex2, w / 2, 0, h / 2, uv.data());
        }
        // room -> camera: the head at the origin looking along -z; the camera's +z out of the lens, its y down
        u.to[0] = 1, u.to[5] = -1, u.to[10] = -1, u.to[15] = 1;
        u.f[0] = u.f[1] = f, u.f[2] = w / 2.f, u.f[3] = h / 2.f;
        u.s[0] = w, u.s[1] = h, u.s[2] = 0.6f * w;
        u.rows[0] = 0, u.rows[1] = h;
        u.palm = 158 / 255.f, u.gain = 1;
    }
};

}  // namespace handcamera
