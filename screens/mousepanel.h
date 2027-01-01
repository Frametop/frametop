// The panel the 3D mouse is on (g_mouseScreen: where its wheel goes, and typing after it), from the
// panels' own events. Shared by vr.cpp's, vrgsapps.cpp's and vrsteamwin.cpp's panels.
//
// SteamVR sends every overlay the notices about a device too, under that device's index: connected or
// gone (VREvent_TrackedDeviceActivated, ...Deactivated), used or left alone (...UserInteractionStarted,
// ...Ended). Taken for the mouse on the panel, each put it on all of them in turn and left it on the last:
// the relay letting go of an idle 3D mouse moved typing to another remote display.
#pragma once
#include "vrpanel.h"

namespace mousepanel {

inline bool PointerEvent(uint32_t type) {
    switch (type) {
        case vr::VREvent_MouseMove:
        case vr::VREvent_MouseButtonDown:
        case vr::VREvent_MouseButtonUp:
        case vr::VREvent_FocusEnter:
        case vr::VREvent_FocusLeave:
        case vr::VREvent_ScrollDiscrete:
        case vr::VREvent_ScrollSmooth:
            return true;
        default:
            return false;
    }
}

// An event of panel `index` (or a popup of its): false if it's no pointer's, for the panel to leave alone.
inline bool Event(int index, const vr::VREvent_t &ev) {
    if (!PointerEvent(ev.eventType)) return false;
    const int ours = ftvr::OurPointer(ev.trackedDeviceIndex);
    if (ev.eventType == vr::VREvent_FocusLeave) {
        // Another controller's laser leaving doesn't take the mouse away.
        if (ours >= 0 && g_mouseScreen == index) g_mouseScreen = -1;
    } else if (ours > 0) {
        g_mouseScreen = index, g_mouseDevice = ev.trackedDeviceIndex;
    }
    return true;
}

}  // namespace mousepanel
