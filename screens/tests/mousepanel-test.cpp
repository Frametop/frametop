// The panel the 3D mouse is on, from SteamVR's events (mousepanel.h), without a running SteamVR.
#include "../mousepanel.h"

#include <cstdio>

namespace {
constexpr uint32_t pointer = 1, controller = 4;
}

namespace ftvr {
int OurPointer(uint32_t d) { return d == pointer ? 1 : d == controller ? -1 : 0; }
}  // namespace ftvr

int g_mouseScreen = -1;
vr::TrackedDeviceIndex_t g_mouseDevice = vr::k_unTrackedDeviceIndexInvalid;

int main() {
    int failed = 0;
    auto check = [&](const char *what, bool ok) {
        std::printf("%s %s\n", ok ? "ok" : "FAIL", what);
        failed += !ok;
    };
    auto send = [](int panel, uint32_t type, uint32_t device = pointer) {
        vr::VREvent_t ev{};
        ev.eventType = type, ev.trackedDeviceIndex = device;
        return mousepanel::Event(panel, ev);
    };
    // Two remote displays (a Mac, a PC) and a screen of the desktop's, as g_screens has them: in order.
    constexpr int screen = 0, mac = 100, pc = 101;
    const auto notice = [&](uint32_t type, uint32_t device = pointer) {
        bool taken = false;
        for (int panel : {screen, mac, pc}) taken |= send(panel, type, device);
        return taken;
    };

    send(mac, vr::VREvent_FocusEnter);
    check("the laser goes on a panel: the mouse is on it", g_mouseScreen == mac && g_mouseDevice == pointer);
    for (uint32_t type : {vr::VREvent_TrackedDeviceActivated, vr::VREvent_TrackedDeviceDeactivated,
                          vr::VREvent_TrackedDeviceUserInteractionStarted, vr::VREvent_TrackedDeviceUserInteractionEnded,
                          vr::VREvent_PropertyChanged}) {
        const bool taken = notice(type);
        char what[96];
        std::snprintf(what, sizeof what, "a notice about its device (%u) to every panel moves nothing", type);
        check(what, !taken && g_mouseScreen == mac);
        g_mouseScreen = mac;   // (each on its own)
    }
    for (uint32_t type : {vr::VREvent_MouseMove, vr::VREvent_MouseButtonDown, vr::VREvent_MouseButtonUp,
                          vr::VREvent_ScrollDiscrete, vr::VREvent_ScrollSmooth}) {
        g_mouseScreen = mac;
        const bool taken = send(pc, type);
        char what[96];
        std::snprintf(what, sizeof what, "the mouse's own event (%u) on another panel takes it there", type);
        check(what, taken && g_mouseScreen == pc);
    }
    check("a controller's laser leaving is a pointer's event", send(pc, vr::VREvent_FocusLeave, controller));
    check("...but leaves the mouse there", g_mouseScreen == pc);
    send(mac, vr::VREvent_MouseMove, controller);
    check("a controller's laser on a panel isn't the mouse", g_mouseScreen == pc);
    send(mac, vr::VREvent_FocusLeave);
    check("the mouse leaving a panel it's no longer on changes nothing", g_mouseScreen == pc);
    send(pc, vr::VREvent_FocusLeave);
    check("the mouse leaves: on no panel", g_mouseScreen == -1);
    notice(vr::VREvent_TrackedDeviceDeactivated);
    check("a notice puts it on none", g_mouseScreen == -1);
    return failed != 0;
}
