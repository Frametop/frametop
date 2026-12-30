// The 3D mouse locked to one window (mouse_lock, the input relay's "mouselock toggle", Meta+Shift+L; issue 149:
// "lock/confine the mouse cursor to a single window for flatscreen game and other").
//
// Locking keeps the pointer on the panel the 3D mouse's laser is on: a floating window, a remote display, an app's
// panel, or a desktop screen, and there on the window under the pointer (its dialogs and menus with it). One of KWin's
// windows is its content, without the title bar and borders. The pointer
// helper does that ("confine KEY U0 V0 U1 V1", pointer/helper/confine.h). The panel's bar and its resize handle
// stay away meanwhile, so nothing at its edge takes the laser.
//
// And a game on one of the desktop's panels that holds the mouse to look round gets the mouse's own motion:
// mouselock.h finds that it does, from KWin's cursor (ft-floatd's KWin script reports it while we ask,
// "cursorwatch 1"), and the relay is told ("mouselook 1") to send motion and buttons through KWin's EIS.
//
// All three are told again each second and drop it by themselves without word (ft-floatd ends with us), so a
// desktop that dies with the mouse locked leaves it free. The lock ends with the key, when its panel hides or goes,
// its window closes, the SteamVR dashboard opens (something there is wanted; one open already stays open beside
// the panels tiled on it), or Frametop pauses for a VR game.
#include "vrpanel.h"
#include "mouselock.h"
#include "vrmouselock.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>

namespace ftvr {

static struct MouseLock {
    int panel = -1;
    bool kwin = false;                  // one of the desktop's own panels: KWin's cursor can be asked about
    bool dashboard = false;             // the dashboard was open last tick
    bool window = false;                // ft-floatd has said where the window is:
    double rect[4] = {0, 0, 1, 1};      // ...L T R B, as fractions of its screen from the top left
    mouselock::Capture capture;
    std::string confined;               // what the helper was told last
    bool look = false;                  // ...and the relay
    int64_t toldMs = 0;
} g_lock;

bool MouseLocked(int panel) { return g_lock.panel >= 0 && g_lock.panel == panel; }

void MouseLockEnd(const char *why) {
    if (g_lock.panel < 0) return;
    std::printf("mouse lock: off panel %d (%s)\n", g_lock.panel + 1, why);
    SendPointer("confine off");
    if (g_lock.look) SendRelay("mouselook 0");
    if (g_lock.kwin) SendFloat("cursorwatch 0");
    g_lock = {};
    ft_vr_notice("2 Mouse free");
}

static void Toggle(char *reply, int size) {
    if (g_lock.panel >= 0) {
        MouseLockEnd("the key");
        return (void)std::snprintf(reply, size, "ok off");
    }
    const int panel = ft_vr_mouse_panel();
    if (panel < 0) {
        ft_vr_notice("3 No window to lock the mouse to|Point the mouse at one first");
        return (void)std::snprintf(reply, size, "error the 3D mouse is on no panel");
    }
    const Screen &s = g_screens[panel];
    g_lock = {};
    g_lock.panel = panel;
    g_lock.kwin = !s.remote && !s.gsapp;
    g_lock.dashboard = vr::VROverlay()->IsDashboardVisible();
    if (g_lock.kwin) SendFloat("cursorwatch 1 " + std::to_string(panel + 1));
    std::printf("mouse lock: on panel %d\n", panel + 1);
    ft_vr_notice("4 Mouse locked to this window|The same keys let it go");
    std::snprintf(reply, size, "ok panel %d", panel + 1);
}

// ft-floatd's report: "cursor MOVED", with "gone" (the window closed, or left this screen) or the window's
// part of its screen, "L T R B" as fractions from the top left.
static void Report(const char *args, char *reply, int size) {
    int moved = 0;
    double l = 0, t = 0, r = 1, b = 1;
    char gone[8] = "";
    if (std::sscanf(args, "%d", &moved) != 1) return (void)std::snprintf(reply, size, "error mouselock cursor 0|1 [gone | L T R B]");
    if (g_lock.panel < 0) return (void)std::snprintf(reply, size, "ok off");
    std::snprintf(reply, size, "ok");
    if (std::sscanf(args, "%*d %7s", gone) == 1 && !std::strcmp(gone, "gone")) return MouseLockEnd("its window closed or moved away");
    g_lock.capture.Report(moved != 0, NowMs());
    if (std::sscanf(args, "%*d %lf %lf %lf %lf", &l, &t, &r, &b) == 4 && l < r && t < b)
        g_lock.window = true, g_lock.rect[0] = l, g_lock.rect[1] = t, g_lock.rect[2] = r, g_lock.rect[3] = b;
}

void MouseLockCommand(const char *args, char *reply, int size) {
    while (*args == ' ') ++args;
    if (!std::strcmp(args, "toggle")) return Toggle(reply, size);
    if (!std::strncmp(args, "cursor ", 7)) return Report(args + 7, reply, size);
    if (*args) return (void)std::snprintf(reply, size, "error mouselock [toggle]");
    if (g_lock.panel < 0) return (void)std::snprintf(reply, size, "ok off");
    std::snprintf(reply, size, "ok panel %d %s", g_lock.panel + 1, g_lock.look ? "look" : "point");
}

// The locked window's part of the panel's buffer (its screen), pixels. A floating window's panel shows a crop of that.
struct Part { double x0, y0, x1, y1; };
static Part LockedPart(const Screen &s) {
    const bool crop = s.floating && s.cropW > 0;
    const double x = crop ? s.cropX : 0, y = crop ? s.cropY : 0, w = crop ? s.cropW : s.width, h = crop ? s.cropH : s.height;
    const Part all{x, y, x + w, y + h};
    if (!g_lock.window) return all;
    const Part p{std::max(all.x0, g_lock.rect[0] * s.width), std::max(all.y0, g_lock.rect[1] * s.height),
                 std::min(all.x1, g_lock.rect[2] * s.width), std::min(all.y1, g_lock.rect[3] * s.height)};
    return p.x0 < p.x1 && p.y0 < p.y1 ? p : all;   // (moving to another place on its output: the crop follows a moment later)
}

void UpdateMouseLock() {
    if (g_lock.panel < 0) return;
    const auto it = g_screens.find(g_lock.panel);
    if (g_paused) return MouseLockEnd("paused");
    if (it == g_screens.end() || !it->second.visible) return MouseLockEnd("its panel hid");
    const bool dashboard = vr::VROverlay()->IsDashboardVisible();
    if (dashboard && !g_lock.dashboard) return MouseLockEnd("the dashboard opened");
    g_lock.dashboard = dashboard;
    const int64_t now = NowMs();
    std::string confine = "confine off";
    char key[vr::k_unVROverlayMaxKeyLength] = "";
    vr::EVROverlayError error = vr::VROverlayError_None;
    vr::VROverlay()->GetOverlayKey(it->second.overlay, key, sizeof key, &error);
    const Screen &s = it->second;
    // A ray's hit is told in the overlay's whole texture (CropOverlay): the buffer, or a cutout of it (CutBounds).
    const bool cut = s.mouseH > 0;
    const double tx = cut ? s.mouseX0 : 0, ty = cut ? s.mouseY0 : 0, tw = cut ? s.cropW : s.width, th = cut ? s.cropH : s.height;
    if (*key && error == vr::VROverlayError_None && tw > 0 && th > 0) {
        const Part p = LockedPart(s);
        char msg[vr::k_unVROverlayMaxKeyLength + 64];
        std::snprintf(msg, sizeof msg, "confine %s %.5f %.5f %.5f %.5f", key, (p.x0 - tx) / tw, 1 - (p.y1 - ty) / th,
                      (p.x1 - tx) / tw, 1 - (p.y0 - ty) / th);
        confine = msg;
    }
    const bool look = g_lock.kwin && g_lock.capture.Held(now);
    if (look != g_lock.look) std::printf("mouse lock: %s\n", look ? "a game holds the mouse: it gets the motion" : "the pointer moves again");
    if (confine == g_lock.confined && look == g_lock.look && now - g_lock.toldMs < 1000) return;
    if (look || g_lock.look) SendRelay(look ? "mouselook 1" : "mouselook 0");
    SendPointer(confine);
    g_lock.confined = confine, g_lock.look = look, g_lock.toldMs = now;
}

}  // namespace ftvr

// The helper stops the pointer a hair inside the edge (its kConfineInset: past that SteamVR's laser flickers off the
// panel), and a game that scrolls its map at the screen's edge waits for the last pixel: that hair counts as it.
void ft_vr_mouse_edge(int screen, double *x, double *y) {
    using namespace ftvr;
    const auto it = g_screens.find(screen);
    if (g_lock.panel != screen || it == g_screens.end()) return;
    const Part p = LockedPart(it->second);
    const double bx = (p.x1 - p.x0) * mouselock::kEdge, by = (p.y1 - p.y0) * mouselock::kEdge;
    *x = mouselock::ToEdge(*x, p.x0, p.x1, bx), *y = mouselock::ToEdge(*y, p.y0, p.y1, by);
}

void ft_vr_mouse_moved(int screen, double x, double y) {
    if (ftvr::g_lock.panel == screen && ftvr::g_lock.kwin) ftvr::g_lock.capture.Motion(x, y, ftvr::NowMs());
}
