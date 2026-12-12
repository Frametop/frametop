// Non-interactive, head-relative targets at Calibration::Check's hand centres.
#pragma once

#include "handfitart.h"
#include "overlaytex.h"

namespace handcamera {

struct FitGuide : FitArt {
    vr::VROverlayHandle_t overlay = vr::k_ulOverlayHandleInvalid;
    int64_t next = 0;
    bool visible = false;
    Calibration::Stage painted = Calibration::Idle;
    const char *hint[2] = {};
    double progress[2] = {};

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
            if (vr->CreateOverlay(handcut::kFitGuide, "Frametop hand fit", &overlay) != vr::VROverlayError_None)
                return fit.Stop();
            Mat rel{};
            rel.m[0][0] = rel.m[1][1] = rel.m[2][2] = 1;
            rel.m[1][3] = float(kFitY + (cy - h/2) / ppm), rel.m[2][3] = -float(kFitDepth);
            vr->SetOverlayInputMethod(overlay, vr::VROverlayInputMethod_None);
            vr->SetOverlaySortOrder(overlay, 101);
            vr->SetOverlayWidthInMeters(overlay, float(w / ppm));
            vr->SetOverlayTransformTrackedDeviceRelative(overlay, vr::k_unTrackedDeviceIndex_Hmd, &rel);
        }
        // No drawing or texture upload while waiting for the wearer.
        bool changed = !visible || painted != fit.stage;
        for (int side : {0, 1}) {
            const double p = fit.current(side).progress();
            changed |= hint[side] != fit.hint[side] || progress[side] != p;
            hint[side] = fit.hint[side];
            progress[side] = p;
        }
        if (!changed) return;
        painted = fit.stage;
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
