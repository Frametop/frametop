// gamescope's windows while a PC streams through Steam (pcstream.h): the gamescope apps
// (vrgsapps.cpp) and Steam's own windows (vrsteamwin.cpp) are Frametop's panels only while their
// setting is on and no stream runs. vr.cpp hands over the two settings as it reads them, and says
// twice a second whether Steam Link's client is the scene app; Remote Play is asked of SteamVR here.
#include "vrpanel.h"
#include "pcstream.h"

#include <cstdio>

namespace ftvr {
namespace {
bool g_apps = false, g_steam = false;   // GSAPP_PANELS and STEAM_DASH_PANEL, as set
pcstream::Kind g_stream = pcstream::Kind::None;

void ApplyApps() { GsSwitch(pcstream::Forwards(g_apps, g_stream), pcstream::Why(g_stream, "GSAPP_PANELS")); }
void ApplySteam() {
    SteamDashSwitch(pcstream::Forwards(g_steam, g_stream), pcstream::Why(g_stream, "STEAM_DASH_PANEL"));
}
}  // namespace

void ForwardApps(bool on) {
    g_apps = on;
    ApplyApps();
}

void ForwardSteam(bool on) {
    g_steam = on;
    ApplySteam();
}

void PcStreamStep(bool linkIsScene) {
    const bool remotePlay = vr::VRApplications()->GetApplicationProcessId(pcstream::kRemotePlayKey) != 0;
    const pcstream::Kind kind = pcstream::Of(remotePlay, linkIsScene);
    if (kind == g_stream) return;
    if (kind == pcstream::Kind::None)
        std::printf("PC stream: %s ended: gamescope's and Steam's windows as their settings say\n", pcstream::Name(g_stream));
    else
        std::printf("PC stream: %s: gamescope's and Steam's windows are their own until it ends\n", pcstream::Name(kind));
    g_stream = kind;
    ApplyApps();
    ApplySteam();
}

const char *PcStreamName() { return pcstream::Name(g_stream); }

}  // namespace ftvr
