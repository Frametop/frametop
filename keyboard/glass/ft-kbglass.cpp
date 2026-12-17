// ft-kbglass: catch lasers over Full Keyboard outside the SteamVR dashboard.
//
// Full Keyboard reads the physical controllers itself there. The glass shields the panel
// behind it from their clicks (#123). Only lasers the keyboard can't read go to ft-kbhost
// as forwarded pointers, since forwarding disables curvature, grips and resizers (#137).
//
// It runs on the SteamOS host, linked as the SteamVR driver is (build.sh), and ends with its stdin.
//   stdin:  place M W H    the panel's pose (3x4, row-major, standing) and size in metres
//           show | hide
//           hold 1 | 0     a handle drag: stay where it is, wide and flat, whatever "place" says,
//                          so a laser's points are on a glass that holds still; then back on the panel
//   stdout: SIDE hover|press|move|up X Y Z [OX OY OZ]
//                                             left or right, the point in the standing universe, and
//                                             where its laser comes from (kbglass::LaserOrigin)
//           SIDE end                          the laser left
//           SIDE scroll DX DY
//           native                            a physical controller reached the glass
//           dashboard                         cancel outstanding gestures for the dashboard
#include "glass.h"

#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

int main() {
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    // As Frametop's other SteamVR clients: background first, so we never start vrserver.
    vr::EVRInitError err = vr::VRInitError_None;
    vr::VR_Init(&err, vr::VRApplication_Background);
    if (err == vr::VRInitError_None) {
        vr::VR_Shutdown();
        vr::VR_Init(&err, vr::VRApplication_Overlay);
    }
    if (err != vr::VRInitError_None) {
        std::fprintf(stderr, "ft-kbglass: SteamVR: %s\n", vr::VR_GetVRInitErrorAsEnglishDescription(err));
        return 1;
    }
    vr::IVROverlay *ov = vr::VROverlay();
    vr::VROverlayHandle_t h = vr::k_ulOverlayHandleInvalid;
    if (ov->CreateOverlay("frametop.kbglass", "Frametop: the glass over the keyboard", &h) != vr::VROverlayError_None) {
        std::fprintf(stderr, "ft-kbglass: can't create the overlay (another copy running?)\n");
        return 1;
    }
    ov->SetOverlaySortOrder(h, 16);   // (over frunner's search, 14, which opens with the keyboard)
    ov->SetOverlayInputMethod(h, vr::VROverlayInputMethod_Mouse);
    ov->SetOverlayFlag(h, vr::VROverlayFlags_MakeOverlaysInteractiveIfVisible, true);
    ov->SetOverlayFlag(h, vr::VROverlayFlags_MultiCursor, true);   // (both hands type at once)
    ov->SetOverlayFlag(h, vr::VROverlayFlags_SendVRSmoothScrollEvents, true);
    ov->SetOverlayFlag(h, vr::VROverlayFlags_NoBackside, true);

    // Where a laser comes from: its device's position, and the head's.
    auto positions = [](uint32_t device, float at[3], float head[3]) {
        vr::TrackedDevicePose_t poses[vr::k_unMaxTrackedDeviceCount];
        if (device >= vr::k_unMaxTrackedDeviceCount) return false;
        vr::VRSystem()->GetDeviceToAbsoluteTrackingPose(vr::TrackingUniverseStanding, 0, poses, vr::k_unMaxTrackedDeviceCount);
        const auto &d = poses[device], &h = poses[vr::k_unTrackedDeviceIndex_Hmd];
        if (!d.bPoseIsValid || !h.bPoseIsValid) return false;
        for (int k = 0; k < 3; ++k) at[k] = d.mDeviceToAbsoluteTracking.m[k][3], head[k] = h.mDeviceToAbsoluteTracking.m[k][3];
        return true;
    };
    kbglass::Glass glass(ov, h, stdout, positions);
    fcntl(STDIN_FILENO, F_SETFL, fcntl(STDIN_FILENO, F_GETFL) | O_NONBLOCK);
    std::string in;
    for (bool run = true; run;) {
        char buf[4096];
        ssize_t n;
        while ((n = read(STDIN_FILENO, buf, sizeof buf)) > 0) in.append(buf, size_t(n));
        if (n == 0) break;   // ft-kbhost went
        for (size_t nl; (nl = in.find('\n')) != std::string::npos; in.erase(0, nl + 1)) glass.Command(in.substr(0, nl).c_str());
        vr::VREvent_t ev;
        while (vr::VRSystem()->PollNextEvent(&ev, sizeof ev))
            if (ev.eventType == vr::VREvent_Quit) vr::VRSystem()->AcknowledgeQuit_Exiting(), run = false;
        glass.Sync(glass.shown() && ov->IsDashboardVisible());
        while (ov->PollNextOverlayEvent(h, &ev, sizeof ev)) {
            if (!glass.visible()) continue;
            if (ev.eventType != vr::VREvent_MouseMove && ev.eventType != vr::VREvent_MouseButtonDown &&
                ev.eventType != vr::VREvent_MouseButtonUp && ev.eventType != vr::VREvent_FocusLeave &&
                ev.eventType != vr::VREvent_ScrollSmooth && ev.eventType != vr::VREvent_ScrollDiscrete) continue;
            auto *sys = vr::VRSystem();
            const auto dev = ev.trackedDeviceIndex;
            const auto role = sys->GetControllerRoleForTrackedDeviceIndex(dev);
            const int side = role == vr::TrackedControllerRole_LeftHand ? 0 : 1;
            char model[128]{};
            const bool ownsRole = (role == vr::TrackedControllerRole_LeftHand || role == vr::TrackedControllerRole_RightHand) &&
                                  sys->GetTrackedDeviceIndexForControllerRole(role) == dev;
            if (ownsRole) sys->GetStringTrackedDeviceProperty(dev, vr::Prop_RenderModelName_String, model, sizeof model);
            glass.Event(ev, side, kbglass::NativeController(side, model, ownsRole));
        }
        if (glass.visible()) glass.Keep();
        pollfd fd{STDIN_FILENO, POLLIN, 0};
        poll(&fd, 1, glass.shown() ? 8 : 1000);
    }
    ov->DestroyOverlay(h);
    vr::VR_Shutdown();
    return 0;
}
