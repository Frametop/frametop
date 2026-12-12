// A non-interactive, head-relative target. Its two ring centres coincide
// with Calibration::Check's hand centres at 42 cm in front of the headset.
#pragma once

#include "fillround.h"
#include "handcamerafit.h"
#include "label.h"
#include "overlaytex.h"

namespace handcamera {

struct FitGuide {
    static constexpr int w = 960, h = 540;
    std::vector<uint8_t> pixels;
    vr::VROverlayHandle_t overlay = vr::k_ulOverlayHandleInvalid;
    int64_t next = 0;
    bool visible = false;

    void Paint(Calibration &fit) {
        pixels.assign(w * h * 4, 0);
        constexpr uint8_t dark[] = {9, 18, 30, 225}, white[] = {250, 252, 255, 255};
        constexpr uint8_t blue[] = {117, 207, 255, 245}, green[] = {68, 240, 180, 245};
        ftvr::FillRound(pixels, w, h, 64, 8, 896, 108, 30, dark);
        const char *title = fit.stage == Calibration::Saved ? "Hand fit saved" :
                            fit.stage == Calibration::Failed ? "Could not save a consistent fit" :
                            fit.stage == Calibration::Backs ? "2 / 2    Turn both palms away" :
                            fit.mismatch ? "New hand size?    Face both palms toward you" : "1 / 2    Face both palms toward you";
        const char *detail = fit.stage == Calibration::Saved ? "Applied to colour and black and white" :
                             fit.stage == Calibration::Failed ? "Try again in Frametop Settings under Hands" :
                             "Spread your fingers in the rings. Hold both poses to save.";
        label::Draw(pixels.data(), w, h, title, 35, w / 2, 38, 255, white);
        label::Draw(pixels.data(), w, h, detail, 26, w / 2, 78, 255, blue);
        if (!fit.active()) return;
        for (int side : {0, 1}) {
            const int cx = w / 2 + (side ? 230 : -230), cy = 310;
            const auto *color = fit.hint[side] ? blue : green;
            double progress = fit.current(side).progress();
            for (int y = -135; y <= 135; ++y)
                for (int x = -135; x <= 135; ++x) {
                    int r2 = x*x + y*y;
                    if (r2 < 125*125 || r2 > 135*135) continue;
                    double turn = std::atan2(double(x), double(-y)) / (2 * M_PI);
                    if (turn < 0) turn += 1;
                    uint8_t *p = &pixels[4 * ((cy + y) * w + cx + x)];
                    std::memcpy(p, color, 4);
                    if (turn > progress) p[3] = 115;
                }
            ftvr::FillRound(pixels, w, h, cx - 146, 462, cx + 146, 520, 22, dark);
            label::Draw(pixels.data(), w, h, fit.hint[side] ? fit.hint[side] : "Hold still", 30, cx, 491, 255, color);
        }
    }

    void Update(int64_t now, Calibration &fit) {
        if (fit.stage == Calibration::Idle && !visible) return;
        auto *vr = vr::VROverlay();
        if (fit.stage == Calibration::Idle) {
            if (visible) vr->HideOverlay(overlay), visible = false;
            return;
        }
        if (now < next) return;
        next = now + 100000000;
        if (!overlay) {
            // The pointer passes through frametop.guide.* even over a panel.
            if (vr->CreateOverlay("frametop.guide.handfit", "Frametop hand fit", &overlay) != vr::VROverlayError_None)
                return fit.Stop();
            Mat rel{};
            rel.m[0][0] = rel.m[1][1] = rel.m[2][2] = 1;
            rel.m[1][3] = -.06f, rel.m[2][3] = -.42f;
            vr->SetOverlayInputMethod(overlay, vr::VROverlayInputMethod_None);
            vr->SetOverlaySortOrder(overlay, 101);
            vr->SetOverlayWidthInMeters(overlay, .48f);
            vr->SetOverlayTransformTrackedDeviceRelative(overlay, vr::k_unTrackedDeviceIndex_Hmd, &rel);
        }
        Paint(fit);
        if (!overlaytex::Stream(overlay, pixels.data(), w, h) || vr->ShowOverlay(overlay) != vr::VROverlayError_None)
            return fit.Stop();
        visible = true;
    }

    void Done() {
        if (overlay) {
            overlaytex::Forget(overlay);
            vr::VROverlay()->DestroyOverlay(overlay);
            overlaytex::Shutdown();
        }
    }
};

}  // namespace handcamera
