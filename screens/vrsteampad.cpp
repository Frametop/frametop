// Which Steam game has the gamepads (steampad.h), said to the input relay ("steampad <app id>|stream|0",
// on a change and each second), which tells Steam (input/steampad.py).
#include "steampad.h"
#include "vrpanel.h"

#include <cstdio>
#include <string>

namespace ftvr {
namespace {
steampad::Owner g_owner;
uint32_t g_said = 0;
int64_t g_saidMs = 0;
std::string Word(uint32_t app) { return app == steampad::kStream ? "stream" : std::to_string(app); }
}  // namespace

void SteamPadClicked(int index) { g_owner.Clicked(index); }
void SteamPadSteamClicked() { g_owner.SteamClicked(); }

void UpdateSteamPad() {
    std::vector<steampad::Panel> games;
    for (const auto &[i, s] : g_screens)
        if (s.gsapp && !s.steamDash && s.shown)
            if (const uint32_t app = GsSteamApp(i)) games.push_back({i, app, TileTiled(i) || s.pinned == kDashboard});
    const uint32_t app = g_owner.Tick(games, GsTheaterApp(), RemotePlays(), vr::VROverlay()->IsDashboardVisible(), g_gameRunning);
    const int64_t now = NowMs();
    if (app == g_said && (!app || now - g_saidMs < 1000)) return;
    if (app != g_said) {
        std::printf("gamepads: %s\n", app ? ("for Steam game " + Word(app)).c_str() : "Steam's own UI");
        std::fflush(stdout);
    }
    g_said = app, g_saidMs = now;
    SendRelay("steampad " + Word(app));
}

}  // namespace ftvr
