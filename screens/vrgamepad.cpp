// Exclusive gamepad mode (Frametop's own; plain "gamepad mode" is SteamVR's, the user's names since
// 2026-12-10) for a panel (user, 2026-10-24: "there will be an 'Enter Gamepad Mode' above the Frametop window.
// When you click on it, interactions with that display should then be done through the gamepad"): its pill, and
// what the mode does here. When it's on and what ends it is padmode.h's.
//
// The pill shows over the panel typing goes to (compositor.c's keys_update: the desktop screen or floating
// window KWin has keyboard focus on, a remote display, or a gamescope app): over a gamescope app's panel
// whenever it has the typing, so a click on a game is enough (user, 2026-11-27: "without having to open the
// Steam menu"), over the others while the Steam menu is open and a game is there (a remote display, or a game
// started on the desktop: ondesktop.h). No game, no mode. Only with the wearer's controllers in use, not on
// the desk or off (user, 2026-12-10: "have gamepad mode only show up if the ... controllers are active, and that
// way, users don't accidentally enter into it"): they are the pad, and a Bluetooth gamepad needs no mode, so for
// a bare hand it was only a mode with no way out. A laser's click on it starts the mode for that
// panel: no laser of ours on any panel (vr.cpp's LasersByMode), so SteamVR leaves the controllers alone, and the
// input relay hears "gamepad desktop|game|remote" every second (the panel's kind; "gamepad off" as it ends) and
// reads the controllers raw into a pad (input/vrpad.py). A gamescope app has a pad of its own there ("game"): a
// game Steam started opens no other (2026-11-27). A Steam game's word has its app id ("gamepad game 2868840"):
// one that reads its controller through Steam Input gets a pad that Steam takes (input/steamactions.py).
// Steam's own page reads the desktop's. With the
// Steam menu open at the click, ft-dashpatch closes it first ("gamepad"): an open dashboard lasers everything.
//
// While it's on the VR keyboard is closed and stays closed (compositor.c): open, it asks SteamVR for its laser
// too (ft-kbglass), and the controllers were never quite the pad's (user, 2026-12-10: "clicking enter gamepad
// mode doesn't enter gamepad mode, I have to manually press a grip"; with the laser on, one grip switches
// SteamVR's own per-hand gamepad mode, which the pill shows when ours is off: padmode.h's Pill).
//
// The pill says how to leave: both grips squeezed. The relay sees them, waits for them to be let go (SteamVR
// takes a squeezed grip for that switch of its own as its laser comes back) and says "padmode off" here, as it
// does when the mouse is used; ft-dashpatch then has SteamVR bring its laser back ("laser"). The Steam menu
// opening ends it too, and so do its game or panel going, a pause, a VR game, and the controllers going off or
// being put down.
//
// Until 2026-11-27 the mode was SteamVR's own, for a dashboard overlay of ours (frametop.gamepad) with the
// dashboard dimmed on its tab: a card floated in front of the wearer for as long as it lasted, the grips did
// nothing, and SteamVR's input focus was the panel clicked last all the same (padmode.h).
#include "vr.h"
#include "vrpanel.h"
#include "fillround.h"
#include "label.h"
#include "ondesktop.h"
#include "overlaytex.h"
#include "padmode.h"
#include "padpill.h"
#include "../conf/vrdevices.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace ftvr {
namespace {

struct GamepadPill {
    vr::VROverlayHandle_t overlay = vr::k_ulOverlayHandleInvalid;  // frametop.gamepad.pill
    int target = -1;          // the panel typing goes to, -1 Steam
    int pad = -1;             // the panel the relay was told has the pad, -1 none
    int64_t padSaidMs = 0;    // ...then
    int shown = -1;           // the panel it shows over now, -1 hidden
    std::string drawn;        // the words it shows ("" none drawn)
    bool drawnLit = false;
    bool hover = false;       // a laser is on it
    bool lasers = false;      // MakeOverlaysInteractiveIfVisible is set
    int px = 0;               // its texture's width
    Mat at = Identity();      // where it is, and how big (m)
    double w = 0, h = 0;
    bool beside = false;      // off the middle: a grab bar is there
} g_pill;
padmode::Mode g_mode;
padmode::Pill g_says;
bool g_steamvrHeld = false;  // SteamVR's own mode had our lasers off at the last tick (UpdatePad)
int64_t g_startedMs = -1;   // the mode came on then, until SteamVR's laser has been looked at (-1)
constexpr int kPillH = 64, kPillText = 30;
constexpr const char *kPillKey = "frametop.gamepad.pill";
constexpr const char *kEnterLabel = "Enter Exclusive Gamepad Mode", *kLeaveLabel = "Exclusive gamepad mode: squeeze both grips to leave",
                    *kSteamVRLabel = "Press one grip button to enter or leave gamepad mode";

void HidePill() {
    if (g_pill.shown < 0) return;
    PinHide(g_pill.overlay);
    g_pill.shown = -1, g_pill.hover = false;
}

// A game started on the Frametop desktop runs (looked for once a second).
bool DeskGame() {
    static int64_t lookedMs = -1;
    static bool runs = false;
    if (lookedMs < 0 || NowMs() - lookedMs >= 1000) lookedMs = NowMs(), runs = ondesktop::Running();
    return runs;
}

// What panel `index` is to a gamepad mode.
padmode::Panel PanelOf(int index) {
    const auto it = g_screens.find(index);
    if (it == g_screens.end()) return {};
    const Screen &s = it->second;
    return {s.visible, s.gsapp && !s.steamDash, s.remote, !s.gsapp && !s.remote && DeskGame()};
}

void DrawPill(const char *text, bool lit) {
    const int H = kPillH, W = label::Width(text, kPillText) + 2 * 30;
    std::vector<uint8_t> px(size_t(W) * H * 4, 0);
    // SteamVR's dark pill, white under a laser
    const uint8_t bg[4] = {uint8_t(lit ? 240 : 24), uint8_t(lit ? 240 : 24), uint8_t(lit ? 244 : 30), uint8_t(lit ? 240 : 200)};
    const uint8_t fg[3] = {uint8_t(lit ? 20 : 245), uint8_t(lit ? 20 : 245), uint8_t(lit ? 24 : 250)};
    FillRound(px, W, H, 2, 2, W - 2, H - 2, (H - 4) / 2, bg);
    label::Draw(px.data(), W, H, text, kPillText, W / 2, H / 2, 255, fg);
    overlaytex::Set(g_pill.overlay, px.data(), W, H);
    const vr::HmdVector2_t scale = {{float(W), float(H)}};
    vr::VROverlay()->SetOverlayMouseScale(g_pill.overlay, &scale);
    g_pill.px = W, g_pill.drawn = text, g_pill.drawnLit = lit;
}

// A controller someone holds (conf/vrdevices.h: not the 3D mouse's, not a tracked hand's) is connected.
// Which they are is looked up once a second.
bool ControllerConnected() {
    static std::vector<vr::TrackedDeviceIndex_t> held;
    static int64_t lookedMs = -1;
    if (lookedMs < 0 || NowMs() - lookedMs >= 1000) {
        lookedMs = NowMs();
        held.clear();
        for (vr::TrackedDeviceIndex_t i = 1; i < vr::k_unMaxTrackedDeviceCount; ++i) {
            if (vr::VRSystem()->GetTrackedDeviceClass(i) != vr::TrackedDeviceClass_Controller) continue;
            char type[64] = "", model[64] = "";
            vr::VRSystem()->GetStringTrackedDeviceProperty(i, vr::Prop_ControllerType_String, type, sizeof type);
            vr::VRSystem()->GetStringTrackedDeviceProperty(i, vr::Prop_ModelNumber_String, model, sizeof model);
            if (ftdev::IsHeld(type, model)) held.push_back(i);
        }
    }
    return std::any_of(held.begin(), held.end(),
                       [](vr::TrackedDeviceIndex_t i) { return vr::VRSystem()->IsTrackedDeviceConnected(i); });
}

// The grab bars round panel s (at p), its own and the other panels', on its surface (padpill.h).
std::vector<barside::Box> BarsRound(const Screen &s, const Mat &p) {
    const Mat inv = Inverse(p);
    std::vector<barside::Box> bars;
    for (const auto &[i, o] : g_screens) {
        Mat op;
        if (!o.visible || o.glueTo >= 0 || !ScreenPose(o, &op)) continue;
        const barside::Box bar = BarBox(o);
        barside::Box on{1e9, -1e9, 1e9, -1e9};
        bool front = true;   // (not one round behind a curved panel's middle: that's nowhere on it)
        for (const double cu : {bar.u0, bar.u1})
            for (const double cv : {bar.v0, bar.v1}) {
                const Mat c = Mul(inv, Mul(op, OnSurface(o, cu, cv, 0)));
                const double x = c.m[0][3], v = c.m[1][3], z = c.m[2][3];
                if (s.curve > 0 && z >= s.curve) front = false;
                const double u = s.curve > 0 ? s.curve * std::atan2(x, s.curve - z) : x;
                on = barside::Union(on, {u, u, v, v});
            }
        if (front) bars.push_back(on);
    }
    return bars;
}

// The mode ended (`why`): said once. `laser`: SteamVR is asked for its laser back.
void Ended(const char *why, bool laser) {
    std::printf("gamepad mode: over (%s)\n", why);
    std::fflush(stdout);
    if (laser) SendDashpatch("laser");
}

}  // namespace

int PadPanel() { return g_mode.For(); }
bool PadHoldsLasers() { return g_mode.Holds(); }
bool PadLaserGrace() { return g_mode.Grace(NowMs()); }
int TypingPanel() { return g_pill.target; }

// A game's panel has the typing, and the wearer's controllers are in use: what the pill shows over, and what
// SteamVR's own gamepad mode may hold our lasers for (vr.cpp's SteamVRGamepad).
bool PadOffered() {
    return !g_paused && !g_gameRunning && padmode::Offered(PanelOf(g_pill.target), vr::VROverlay()->IsDashboardVisible()) &&
           ControllersInUse() && ControllerConnected();
}

// Each tick: over its panel's top edge, centred; or hidden. Its size is the same angle at any distance, as the
// carousel's.
void UpdatePill() {
    const bool on = g_mode.Holds();
    const auto it = g_screens.find(on ? g_mode.For() : g_pill.target);
    if (it == g_screens.end() || !it->second.visible || g_paused || g_gameRunning) return HidePill();
    const Screen &s = it->second;
    if (!on && !PadOffered()) return HidePill();
    Mat p, head;
    if (!ScreenPose(s, &p)) return HidePill();
    if (g_pill.overlay == vr::k_ulOverlayHandleInvalid) {
        if (vr::VROverlay()->CreateOverlay(kPillKey, "Frametop: Enter Exclusive Gamepad Mode", &g_pill.overlay) != vr::VROverlayError_None)
            return;
        vr::VROverlay()->SetOverlayInputMethod(g_pill.overlay, vr::VROverlayInputMethod_Mouse);
        vr::VROverlay()->SetOverlaySortOrder(g_pill.overlay, 10);
        vr::VROverlay()->SetOverlayFlag(g_pill.overlay, vr::VROverlayFlags_SendVRDiscreteScrollEvents, true);   // (a carry's wheel over it: PollOverlay)
        AnnounceOverlay(kPillKey);   // (the 3D mouse's ray finds it)
    }
    const padmode::Says says = g_says.Step(on, (SteamVRHands() & 3) != 0 || SteamVRGamepad(), NowMs());
    const char *text = says == padmode::Says::Leave ? kLeaveLabel : says == padmode::Says::SteamVR ? kSteamVRLabel : kEnterLabel;
    const bool lit = g_pill.hover && !on;
    if (g_pill.drawn != text || g_pill.drawnLit != lit) DrawPill(text, lit);
    if (g_pill.lasers != s.lasers) {
        g_pill.lasers = s.lasers;
        vr::VROverlay()->SetOverlayFlag(g_pill.overlay, vr::VROverlayFlags_MakeOverlaysInteractiveIfVisible, s.lasers);
    }
    // 0.45 mm a pixel at 1 m (30 px text: about 0.8 deg), a third of its height over the edge
    const bool haveHead = DevicePose(vr::k_unTrackedDeviceIndex_Hmd, &head);
    const double d = haveHead ? std::max(0.3, Apart(head, p)) : 1.0;
    // ...beside a grab bar that's there, and a little nearer the head than its panel, the same size to the eye:
    // in front of the bars and the resize edges, which else took the laser from it (padpill.h).
    const double mpp = 0.00045 * d, h = kPillH * mpp, w = g_pill.px * mpp, v = s.heightMetres() / 2 + h / 3 + h / 2;
    // (once beside one, till it's half a pill clear of the middle: not back and forth at the line)
    const double reach = g_pill.beside && g_pill.shown == it->first ? h : h / 2;
    const double u = padpill::Along(w / 2, v - reach, v + reach, h / 4, BarsRound(s, p));
    g_pill.beside = u != 0;
    g_pill.w = w * (1 - padpill::kNear), g_pill.h = h * (1 - padpill::kNear);
    vr::VROverlay()->SetOverlayWidthInMeters(g_pill.overlay, float(g_pill.w));
    vr::VROverlay()->SetOverlayCurvature(g_pill.overlay, s.curve > 0 ? float(std::min(1.0, w / (2 * M_PI * s.curve))) : 0.f);
    g_pill.at = Mul(p, OnSurface(s, u, v, 0.003));
    if (haveHead)
        for (int i = 0; i < 3; ++i) g_pill.at.m[i][3] += float(padpill::kNear * (head.m[i][3] - g_pill.at.m[i][3]));
    vr::VROverlay()->SetOverlayTransformAbsolute(g_pill.overlay, vr::TrackingUniverseStanding, &g_pill.at);
    if (g_pill.shown != it->first) {
        PinShow(g_pill.overlay);
        g_pill.shown = it->first;
    }
}

// A laser on it: it's the pill's, and lights no resize edge and brings up no bar under it (UpdateControls).
bool LaserOnPill(const Mat &laser) {
    double x, y;
    return g_pill.shown >= 0 && RayOnPlane(g_pill.at, laser, &x, &y) && std::fabs(x) <= g_pill.w / 2 && std::fabs(y) <= g_pill.h / 2;
}

// Its input: a laser over it lights it, a click starts gamepad mode for its panel.
void PollPill(void (*handle)(const struct ft_event *, void *), void *data) {
    vr::VREvent_t ev;
    while (PollOverlay(g_pill.overlay, &ev)) {
        if (ev.eventType == vr::VREvent_FocusEnter || ev.eventType == vr::VREvent_MouseMove) {
            g_pill.hover = true;
        } else if (ev.eventType == vr::VREvent_FocusLeave) {
            g_pill.hover = false;
        } else if (ev.eventType == vr::VREvent_MouseButtonDown && ev.data.mouse.button == vr::VRMouseButton_Left) {
            if (g_pill.shown < 0 || g_mode.Holds() || !padmode::HasGame(PanelOf(g_pill.shown))) continue;
            const bool menu = g_mode.Click(g_pill.shown, vr::VROverlay()->IsDashboardVisible(), NowMs());
            if (menu) SendDashpatch("gamepad");
            std::printf("gamepad pill: clicked (%s): gamepad mode for panel %d%s\n", DeviceLabel(ev.trackedDeviceIndex).c_str(),
                        g_pill.shown + 1, menu ? ", once the Steam menu has closed" : "");
            std::fflush(stdout);
        } else if (ev.eventType == vr::VREvent_MouseButtonUp) {
            EndDragsBy(ev.trackedDeviceIndex);
            ReleaseAwayBy(ev.trackedDeviceIndex, ev.data.mouse.button, handle, data);
        }
    }
}

// Each tick: the mode's own ends, and while it's on the relay hears every second which kind of panel has the
// pad, and once as it ends.
void UpdatePad() {
    const int64_t now = NowMs();
    const padmode::Controllers held = !g_mode.Holds() || !ControllerConnected() ? padmode::Controllers::Off :
                                      ControllersInUse() ? padmode::Controllers::Used : padmode::Controllers::Down;
    if (const char *why = g_mode.Tick(vr::VROverlay()->IsDashboardVisible(), padmode::HasGame(PanelOf(g_mode.For())),
                                      g_paused || g_gameRunning, held, now))
        Ended(why, !std::strcmp(why, padmode::kNoControllers));   // (its laser back, for the hands)
    // The game SteamVR's own mode was for has closed, and SteamVR is still in it: its laser back too.
    const bool steamvrHolds = SteamVRGamepad();
    if (g_steamvrHeld && !steamvrHolds && SteamVRSaysGamepad() && ControllersInUse() && !g_paused &&
        !padmode::HasGame(PanelOf(g_pill.target))) {
        std::printf("SteamVR's gamepad mode: no game left for it, its laser is asked for\n");
        std::fflush(stdout);
        SendDashpatch("laser");
    }
    g_steamvrHeld = steamvrHolds;
    const int want = g_mode.Panel();
    // SteamVR's laser should be off by now: something else of someone's keeps it on (the keyboard did,
    // 2026-12-10), and one grip then switches SteamVR's own gamepad mode. For the log.
    if (want < 0) g_startedMs = -1;
    else if (g_pill.pad < 0) g_startedMs = now;
    else if (g_startedMs >= 0 && now - g_startedMs >= 2000) {
        g_startedMs = -1;
        std::printf("gamepad mode: SteamVR's laser is %s\n", SteamVRHands() & 4 ? "still on: some overlay asks for it" : "off");
        std::fflush(stdout);
    }
    if (want == g_pill.pad && (want < 0 || now - g_pill.padSaidMs < 1000)) return;
    const bool remote = want >= 0 && g_screens[want].remote;
    const bool game = want >= 0 && g_screens[want].gsapp && !g_screens[want].steamDash;
    if (want != g_pill.pad) {
        if (want >= 0) {
            std::printf("gamepad mode: the pad is for panel %d (%s)\n", want + 1,
                        remote ? "a remote display" : game ? "a gamescope app" : "the desktop");
            std::fflush(stdout);
        }
        // The remote display that had the pad lets it go now: the relay's own "pad off" comes after
        // our "gamepad off" below, once the pad is no screen's, and compositor.c drops it (issue 105:
        // the host kept an idle Xbox pad for about 30 s).
        if (g_pill.pad >= 0 && g_screens.count(g_pill.pad) && g_screens[g_pill.pad].remote)
            ft_remote_pad(g_pill.pad, "pad off");
    }
    g_pill.pad = want, g_pill.padSaidMs = now;
    const uint32_t app = game ? GsSteamApp(want) : 0;
    SendRelay(want < 0 ? "gamepad off" : remote ? "gamepad remote" : !game ? "gamepad desktop" :
              app ? "gamepad game " + std::to_string(app) : "gamepad game");
}

// "padmode off <why>" on @ft_screens: the relay's (both grips, the mouse).
bool PadLeave(const char *why) {
    if (!g_mode.Leave(NowMs())) return false;
    Ended(why, true);
    return true;
}

// The "gamepadpill" command's reply.
void PadState(char *reply, int size) {
    std::snprintf(reply, size, "ok over %d shown %d pad %d ours %d lasers %d hover %d", g_pill.target + 1, g_pill.shown + 1,
                  g_pill.pad + 1, g_mode.Holds() ? 1 : 0, g_pill.lasers ? 1 : 0, g_pill.hover ? 1 : 0);
}

}  // namespace ftvr

using namespace ftvr;

void ft_vr_gamepad_target(int screen) {
    if (!g_vr || g_pill.target == screen) return;
    g_pill.target = screen;
    std::printf("gamepad pill: over %s\n", screen < 0 ? "nothing (typing goes to Steam)" : ("panel " + std::to_string(screen + 1)).c_str());
    std::fflush(stdout);
}

int ft_vr_gamepad_screen(void) { return g_vr ? g_pill.pad : -1; }

bool ft_vr_gamepad_on(void) { return g_vr && g_mode.Holds(); }

void ft_vr_gamepad_leave(const char *why) {
    if (g_vr) PadLeave(why);
}
