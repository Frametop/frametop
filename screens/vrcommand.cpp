// ft-screens' commands (from vr.cpp, 2026-11-26): ft_vr_command parses a line from the control
// socket (vrcmd.h: its verb and arguments) and hands it to its group's handler. The panel, readout
// and visibility groups are here; the others live beside the state they change (the tiles'
// TileCommand, the recentre's RecentreCommand, and vr.cpp's lazy susan, room shift, hands, pointer
// helper's words and floating windows). The handlers change the panels through vrpanel.h.
#include "vrcommand.h"
#include "vrcarry.h"
#include "universefix.h"
#include "../conf/ft_conf.h"
#include "../conf/vrscene.h"  // after openvr.h (vrpanel.h): ftscene::Name

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

using namespace ftvr;

// fn on screen <which> (a number) or on every screen but the floating windows ("all"): false
// when there is no such screen.
template <typename Fn>
static bool EachScreen(const char *which, Fn fn) {
    if (std::strcmp(which, "all") == 0) {
        for (auto &[i, s] : g_screens)
            if (!s.floating) fn(s);
        return true;
    }
    Screen *s = Find(std::atoi(which));
    if (s) fn(*s);
    return s != nullptr;
}

// ft_vr_command's handlers, one per group of commands: a verb's case goes in the handler of the
// group vrcmd::GroupOf (vrcmd.h) names.

// A panel's place, width, curve and pin, and which one gets typing.
static void PanelCommand(vrcmd::Verb verb, vrcmd::Cmd &parsed, const char *cmd, char *reply, int size) {
    int &n = parsed.n;
    double &x = parsed.x;
    double &y = parsed.y;
    double &z = parsed.z;
    double &yaw = parsed.yaw;
    double &pitch = parsed.pitch;
    double &roll = parsed.roll;
    double &w = parsed.w;
    char(&word)[16] = parsed.word;
    char(&hand)[16] = parsed.hand;
    float(&r)[12] = parsed.r;
    const int got = parsed.got;
    switch (verb) {
    case vrcmd::Place: {
        Screen *s = Find(n);
        if (!s) return (void)std::snprintf(reply, size, "error no screen %d", n);
        // An anchored panel's place is the dashboard tiles' ("anchor N off" first): a profile or a reset
        // placing every screen leaves it where it is.
        if (TileAnchored(n - 1)) return (void)std::snprintf(reply, size, "ok anchored");
        LayoutPlaced(n - 1);
        EndDrag(*s);
        SpinForget(n - 1);
        s->dashWait = false;
        SetAbsolute(*s, PanelPose(x, y, z, yaw, pitch, roll));
        std::snprintf(reply, size, "ok");
        return;
    }
    case vrcmd::Width: {
        Screen *s = Find(n);
        if (!s) return (void)std::snprintf(reply, size, "error no screen %d", n);
        if (TileTiled(n - 1)) return (void)std::snprintf(reply, size, "ok anchored");   // (its tile sizes it)
        SetWidth(*s, w);
        std::snprintf(reply, size, "ok");
        return;
    }
    case vrcmd::CurveOnOff: {
        Screen *s = Find(n);
        if (!s) return (void)std::snprintf(reply, size, "error no screen %d", n);
        SettleCurve(*s);
        if ((s->curve > 0) != (word[1] == 'n')) ToggleCurve(*s);
        std::snprintf(reply, size, "ok %.3f", s->curve);
        return;
    }
    case vrcmd::BarSide: {
        if (!Find(n)) return (void)std::snprintf(reply, size, "error no screen %d", n);
        barside::Side side;
        barside::Inset inset;
        if (!std::strcmp(word, "menu") || !std::strcmp(word, "edges")) OpenBarMenu(n - 1, 0, word[0] == 'e');
        else if (barside::Parse(word, &inset)) SetBarInset(n - 1, inset, "command");
        else if (!barside::Parse(word, &side))
            return (void)std::snprintf(reply, size, "error bottom, top, left, right, inside, outside, default, menu or edges");
        else SetBarSide(n - 1, side, "command");
        std::snprintf(reply, size, "ok");
        return;
    }
    case vrcmd::Curve: {
        Screen *s = Find(n);
        if (!s) return (void)std::snprintf(reply, size, "error no screen %d", n);
        SettleCurve(*s);
        s->curve = CurveFor(*s, w > 0 ? std::max(0.5, w) : 0);   // (curved: at the radius set by hand, if one is)
        ApplyCurve(*s);
        PlaceChrome(*s);
        std::snprintf(reply, size, "ok");
        return;
    }
    case vrcmd::CurveSet: {
        Screen *s = Find(n);
        if (!s) return (void)std::snprintf(reply, size, "error no screen %d", n);
        SetCurveRadius(*s, w);
        std::snprintf(reply, size, "ok %.3f %.3f", s->curve, s->curveSet);
        return;
    }
    case vrcmd::SizeLock: {
        if (!SetSizeLock(n - 1, word[1] == 'n', "command")) return (void)std::snprintf(reply, size, "error no screen %d", n);
        std::snprintf(reply, size, "ok");
        return;
    }
    case vrcmd::GameFloat: {
        if (!Find(n)) return (void)std::snprintf(reply, size, "error no screen %d", n);
        if (!SetGameFloat(n - 1, word[1] == 'n', "command")) return (void)std::snprintf(reply, size, "error screen %d stops for a game", n);
        std::snprintf(reply, size, "ok");
        return;
    }
    case vrcmd::Shortcuts: {
        if (!ShortcutsAre(n - 1, word, parsed.rest)) return (void)std::snprintf(reply, size, "error no screen %d", n);
        std::snprintf(reply, size, "ok");
        return;
    }
    case vrcmd::Pin: {
        if (std::strcmp(hand, "left") && std::strcmp(hand, "right") && std::strcmp(hand, "head") && std::strcmp(hand, "dashboard") &&
            std::strcmp(hand, "tiled"))
            return (void)std::snprintf(reply, size, "error pin to left, right, head, dashboard, or tiled");
        if (!std::strcmp(hand, "tiled")) {
            // On the dashboard's tiles (dashtiles.h): they place it. Not seen yet this run: in the room until it first opens.
            const bool found = EachScreen(word, [&](Screen &s) { TileAnchor(ScreenIndexOf(s), dashtiles::Stay::Default, "pin tiled"); });
            std::snprintf(reply, size, !found ? "error no such screen" : Dash().ever ? "ok" : "ok waiting for the dashboard to open");
            return;
        }
        const vr::TrackedDeviceIndex_t dev = HandDevice(hand);
        if (dev == kDashboard) {
            // To the dashboard, off the tiles (user, 2026-11-27: "floating in world displays but justified to when
            // the dashboard opens ... completely separate from tiled mode"): a panel in the room that rides on
            // Steam's bar's frame, where it is now or at the pose given (a profile's). Not seen yet this run: in
            // the room until it first opens (WaitForDash).
            const bool found = EachScreen(word, [&](Screen &s) {
                Mat p, rel = Identity();
                if (got != 14) return PinToDash(s, ScreenIndexOf(s), "pin dashboard");
                EndDrag(s);
                TileInRoom(ScreenIndexOf(s), "pin dashboard");
                for (int k = 0; k < 12; ++k) rel.m[k / 4][k % 4] = r[k];
                if (Dash().ever) PinIn(s, kDashboard, rel, levelpin::Rigid);
                else if (ScreenPose(s, &p)) WaitForDash(s, p, &rel);
            });
            std::snprintf(reply, size, !found ? "error no such screen" : Dash().ever ? "ok" : "ok waiting for the dashboard to open");
            return;
        }
        Mat c;
        if (dev == vr::k_unTrackedDeviceIndex_Hmd && !DevicePose(dev, &c))
            return (void)std::snprintf(reply, size, "error no head pose (headset off?)");
        if (dev == kNone || !DevicePose(dev, &c))
            return (void)std::snprintf(reply, size, "error no %s controller tracked", hand);
        Mat rel = Identity();
        for (int k = 0; k < 12; ++k) rel.m[k / 4][k % 4] = r[k];
        const bool found = EachScreen(word, [&](Screen &s) {
            Mat p;
            EndDrag(s);
            TileUnanchor(ScreenIndexOf(s), "pinned elsewhere");
            if (got == 14 && dev == vr::k_unTrackedDeviceIndex_Hmd) PinAt(s, dev, Mul(c, rel));   // level or not
            else if (got == 14) Pin(s, dev, rel);
            else if (ScreenPose(s, &p)) PinAt(s, dev, p);
        });
        std::snprintf(reply, size, found ? "ok" : "error no such screen");
        return;
    }
    case vrcmd::Unpin: {
        const bool found = EachScreen(word, [&](Screen &s) {
            Mat p;
            s.dashWait = false;
            TileUnanchor(ScreenIndexOf(s), "unpin");
            if (s.pinned != kNone && ScreenPose(s, &p)) SetAbsolute(s, p);
        });
        std::snprintf(reply, size, found ? "ok" : "error no such screen");
        return;
    }
    case vrcmd::Get: {
        Screen *s = Find(n);
        Mat m;
        if (!s) return (void)std::snprintf(reply, size, "error no screen %d", n);
        if (!ScreenPose(*s, &m)) return (void)std::snprintf(reply, size, "error screen %d has no pose", n);
        int len = std::snprintf(reply, size,
                                "ok %.4f %.4f %.4f  %.5f %.5f %.5f  %.5f %.5f %.5f  %.5f %.5f %.5f  %.4f %.4f %.3f %s",
                                m.m[0][3], m.m[1][3], m.m[2][3], m.m[0][0], m.m[1][0], m.m[2][0], m.m[0][1], m.m[1][1],
                                m.m[2][1], m.m[0][2], m.m[1][2], m.m[2][2], s->metres, s->heightMetres(), s->curve,
                                TileAnchored(n - 1)  ? "tiled"   // (the tiles place it: no pin of its own to report)
                                : s->pinned != kNone ? HandName(s->pinned)
                                : s->dashWait        ? "dashboard"
                                                     : "none");
        // pinned: what it rides on -> it (a floor pin: the headset; the dashboard: its bar); waiting for the
        // dashboard: the pin it came with, if any
        if (!TileAnchored(n - 1) && (s->pinned != kNone || (s->dashWait && s->dashHasRel))) {
            const Mat rel = s->pinned != kNone ? HeadRel(*s) : s->dashRel;
            for (int k = 0; k < 12 && len < size; ++k)
                len += std::snprintf(reply + len, size - len, " %.5f", rel.m[k / 4][k % 4]);
        }
        return;
    }
    case vrcmd::Pose: {
        Screen *s = Find(n);
        if (!s) return (void)std::snprintf(reply, size, "error no screen %d", n);
        Mat m{};
        for (int k = 0; k < 12; ++k) m.m[k / 4][k % 4] = r[k];
        if (TileAnchored(n - 1)) return (void)std::snprintf(reply, size, "ok anchored");   // (as place)
        LayoutPlaced(n - 1);
        EndDrag(*s);
        SpinForget(n - 1);
        s->dashWait = false;
        SetAbsolute(*s, m);
        std::snprintf(reply, size, "ok");
        return;
    }
    case vrcmd::Front: {
        // Typing and the active window go to panel N where it is, as after a spin to it (frunner,
        // for a pinned panel, which doesn't spin).
        if (!Find(n)) return (void)std::snprintf(reply, size, "error no panel %d", n);
        SpinToFront(n - 1);
        std::snprintf(reply, size, "ok");
        return;
    }
    default:
        std::snprintf(reply, size, "error unknown command");
    }
}

// What the screens, the head and the switches are now (read only).
static void ReadoutCommand(vrcmd::Verb verb, vrcmd::Cmd &parsed, const char *cmd, char *reply, int size) {
    switch (verb) {
    case vrcmd::Screens: {
        // KWin's screens only: ft-layout, Display Settings and ft-floatd count KWin's outputs
        // by it. Remote screens are listed by "remotes" (remote.c).
        const auto kwin = [](const Screen &s) { return s.Desktop(); };
        const size_t count = std::count_if(g_screens.begin(), g_screens.end(), [&](auto &e) { return kwin(e.second); });
        int len = std::snprintf(reply, size, "ok %zu", count);
        for (auto &[i, s] : g_screens)
            if (len < size && kwin(s))
                len += std::snprintf(reply + len, size - len, " %d:%dx%d:%.3f", i + 1, s.width, s.height, s.metres);
        return;
    }
    case vrcmd::Universe: {
        const uint64_t u = ReadUniverse();
        std::snprintf(reply, size, "ok %llu %s", (unsigned long long)u, universefix::KindName(UniverseKind(u)));
        return;
    }
    case vrcmd::Head: {
        Mat m;
        if (!DevicePose(vr::k_unTrackedDeviceIndex_Hmd, &m))
            return (void)std::snprintf(reply, size, "error no head pose (headset off?)");
        std::snprintf(reply, size, "ok %.4f %.4f %.4f %.2f", m.m[0][3], m.m[1][3], m.m[2][3],
                      std::atan2(m.m[0][2], m.m[2][2]) * 180 / M_PI);
        return;
    }
    case vrcmd::Reach: {
        // Where both hand controllers are on the floor, for the program that pulls you through a
        // shared room by them (together/ft-roommove). In a game they are the game's.
        if (g_gameRunning) return (void)std::snprintf(reply, size, "error a game has the controllers");
        Mat hand[2];
        const char *side[2] = {"left", "right"};
        for (int i = 0; i < 2; ++i) {
            const vr::TrackedDeviceIndex_t dev = HandDevice(side[i]);
            if (!IsHandController(dev) || !DevicePose(dev, &hand[i]))
                return (void)std::snprintf(reply, size, "error no %s controller tracked", side[i]);
        }
        std::snprintf(reply, size, "ok %.4f %.4f %.4f %.4f %.4f %.4f", hand[0].m[0][3], hand[0].m[1][3], hand[0].m[2][3],
                      hand[1].m[0][3], hand[1].m[1][3], hand[1].m[2][3]);
        return;
    }
    case vrcmd::GamepadPill: return PadState(reply, size);
    case vrcmd::Concealed: {
        int len = std::snprintf(reply, size, "ok");
        for (auto &[i, s] : g_screens)
            if (len < size && !s.floating && s.alone) len += std::snprintf(reply + len, size - len, " %d", i + 1);
        return;
    }
    case vrcmd::Debug: {
        // One line for scripts/report.sh: what decides whether a laser drags.
        std::string drags;
        for (const auto &[index, s] : g_screens)
            if (s.drag != Drag::None)
                drags += (drags.empty() ? "" : ",") + std::to_string(index + 1) + ":" + DragName(s.drag) + ":" +
                         DeviceLabel(s.dragDevice);
        std::snprintf(reply, size,
                      "ok dashboard=%d steam_front=%d mode=%s manual=%d lasers=%s game=%d paused=%d "
                      "press=%#x by=%s on=%d mouse=%d/%d catcher=%d drags=%s scene=%s stream=%s",
                      vr::VROverlay()->IsDashboardVisible() ? 1 : 0, SteamInFront() ? 1 : 0,
                      ModeName(), g_manual ? 1 : 0,
                      LasersName(), g_gameRunning ? 1 : 0, g_paused ? 1 : 0, g_press.buttons,
                      DeviceLabel(g_press.device).c_str(), g_press.screen + 1, g_mouseScreen + 1,
                      ft_vr_mouse_screen() + 1, g_catcherShown ? 1 : 0,
                      drags.empty() ? "-" : drags.c_str(), ftscene::Name(g_scene), PcStreamName());
        return;
    }
    case vrcmd::State: {
        std::snprintf(reply, size, "ok %s %d %.0f %s %.0f %s %d %s %u", ModeName(), g_manual ? 1 : 0, g_wristAngle,
                      g_gestureHand.c_str(), g_gestureAngle, LasersName(), g_gameRunning ? 1 : 0,
                      g_inGames == InGames::Hide ? "hide" : "visible", g_switchGen);
        return;
    }
    default:
        std::snprintf(reply, size, "error unknown command");
    }
}

// When the panels and the lasers show: the modes, hide and show, pause.
static void VisibilityCommand(vrcmd::Verb verb, vrcmd::Cmd &parsed, const char *cmd, char *reply, int size) {
    double &w = parsed.w;
    char(&word)[16] = parsed.word;
    char(&hand)[16] = parsed.hand;
    unsigned &pad = parsed.pad;
    unsigned &app = parsed.app;
    switch (verb) {
    case vrcmd::Visibility: {
        const std::string m = word;
        if (m == "always") g_mode = Mode::Always;
        else if (m == "dashboard") g_mode = Mode::Dashboard;
        else if (m == "gesture") g_mode = Mode::Gesture;
        else if (m == "toggle") g_mode = Mode::Toggle;
        else return (void)std::snprintf(reply, size, "error modes: always dashboard gesture toggle");
        g_manual = false;
        g_hideKeep.Reset();
        ++g_switchGen;
        std::snprintf(reply, size, "ok %s", ModeName());
        return;
    }
    case vrcmd::Wrist: {
        g_wristAngle = std::clamp(w, 10.0, 180.0);
        std::snprintf(reply, size, "ok");
        return;
    }
    case vrcmd::Gesture: {
        g_gestureHand = std::strcmp(hand, "right") == 0 ? "right" : "left";
        g_gestureAngle = std::clamp(w, 5.0, 90.0);
        std::snprintf(reply, size, "ok");
        return;
    }
    case vrcmd::ConcealReveal: {
        const bool hide = cmd[0] == 'c';
        const Screen *one = std::strcmp(word, "all") ? Find(std::atoi(word)) : nullptr;
        if (std::strcmp(word, "all") && (!one || one->floating))
            return (void)std::snprintf(reply, size, "error no screen %s", word);
        EachScreen(word, [&](Screen &s) { s.alone = hide; });
        UpdateVisibility();
        std::snprintf(reply, size, "ok");
        return;
    }
    case vrcmd::HideShowToggle: {
        const bool always = EffectiveMode() == Mode::Always;
        const bool shownNow = always ? !g_manual : g_manual;
        const bool want = cmd[0] == 's' ? true : cmd[0] == 'h' ? false : !shownNow;
        g_manual = always ? !want : want;
        g_hideKeep.Said(!std::strcmp(cmd, "hide brief"), shownNow);
        ++g_switchGen;
        UpdateVisibility();
        std::snprintf(reply, size, "ok %s", want ? "shown" : "hidden");
        return;
    }
    case vrcmd::Pause: {
        if (!std::strcmp(word, "on") || !std::strcmp(word, "off")) {
            const bool on = !std::strcmp(word, "on");
            if (on != g_paused)
                std::printf("%s\n", on ? "paused for a VR game: everything hidden, KWin slowed down" : "resumed");
            if (on && !g_paused) {   // a carry doesn't go on through a game (the helper would keep the laser)
                CarryLetGo("paused");
                LayoutLetGo("paused");
                CarryFollowEnd();
                CarryTakeCancel();   // a "carry take" from just before doesn't start after the game
                if (g_carryTurnOn) SendPointer("carry turn off"), g_carryTurnOn = false;
            }
            if (on) CheckGame();   // (the relay heard of the game first: a floating panel mustn't blink until we do)
            g_paused = on;
            UpdateVisibility();
        } else if (std::strcmp(word, "state") != 0) {
            return (void)std::snprintf(reply, size, "error pause on|off|state");
        }
        std::snprintf(reply, size, "ok %s", g_paused ? "paused" : "running");
        return;
    }
    case vrcmd::InGames: {
        const Mode before = EffectiveMode();
        if (!std::strcmp(word, "hide")) g_inGames = InGames::Hide;
        else if (!std::strcmp(word, "visible")) g_inGames = InGames::Visible;
        else return (void)std::snprintf(reply, size, "error modes: hide visible");
        // The hide/show switch means something else only in another mode: in the same one it may be
        // what shows the screen this was picked on.
        // (Hidden by you and now following the game: hidden again when it ends, as if it started now.)
        if (EffectiveMode() != before) {
            g_manual = g_hideKeep.Flip(before == Mode::Always, false, g_manual);
            if (EffectiveMode() == Mode::Always) g_hideKeep.Reset();   // (asked to stay up in games: up)
            ++g_switchGen;
        }
        UpdateVisibility();
        std::snprintf(reply, size, "ok %s", word);
        return;
    }
    case vrcmd::SteamvrMode: {
        SteamVRSays(pad, app, parsed.padHands);
        // (no lapse: with ft-dashpatch gone mid-theater Steam's windows just stay Steam's)
        SteamDashTheater(parsed.steamTheater != 0);
        GsTheaterWord(parsed.gameTheater);
        UpdateLasers();
        std::snprintf(reply, size, "ok");
        return;
    }
    case vrcmd::PadMode: {
        const bool was = PadLeave(*word ? word : "asked");
        UpdateLasers();
        std::snprintf(reply, size, "ok %s", was ? "off" : "not on");
        return;
    }
    case vrcmd::Controllers: {
        const std::string m = word;
        if (m == "always") g_lasers = Lasers::Always;
        else if (m == "outside_games") g_lasers = Lasers::OutsideGames;
        else if (m == "dashboard") g_lasers = Lasers::Dashboard;
        else return (void)std::snprintf(reply, size, "error modes: always outside_games dashboard");
        UpdateLasers();
        std::snprintf(reply, size, "ok %s", LasersName());
        return;
    }
    default:
        std::snprintf(reply, size, "error unknown command");
    }
}

// The pointer helper's words, the hands' features and the cutouts: vr.cpp, beside the hands' state
// (HelperWordCommand, HandFeatureCommand, CutoutsCommand).

// The dashboard tiles' command (anchor, stay, tile, tiles, floatapp): vrtiles.cpp.

// Floating windows' commands: vr.cpp, beside their state (FloatCommand).

// Control commands (datagrams on @ft_screens, replies to the sender):
//   place <screen> <x> <y> <z> <yaw> <pitch> <roll>   centre (standing universe) and facing
//   width <screen> <metres>
//   curve <screen> <radius>   cylinder radius in metres; 0 = flat
//   curve <screen> on|off     on: the radius is the head's distance to it now -> "ok <radius>"
//   curveset <screen> <radius>   the radius it has whenever it's curved, set by hand (0.25 to 20 m), in place
//                             of its distance from the head; 0: its distance again -> "ok <curve> <set>"
//   sizelock <screen> on|off  its size locked: no resize handle, corner or edge, by laser or by hand
//                             (remembered by the panel's key; Lock Size in its bar's menu, vrsizelock.cpp)
//   gamefloat <screen> on|off   Float in World: it stays shown inside a game, paused or not (remembered
//                             by the panel's key; its bar's menu, vrgamefloat.cpp)
//   shortcuts <screen> on|off|none [name]   whether what it shows gets the keyboard shortcuts: ft-floatd's
//                             and the input relay's answer for its bar's menu (vrshortcuts.cpp)
//   barside <screen> bottom|top|left|right|menu   the edge its grab bar and buttons are on (remembered
//                             by the panel's key), or open the bar's right-click menu at its middle
//   pin <screen|all> <left|right|head|dashboard> [12 numbers]   pin to that hand's controller,
//                             the headset, or the SteamVR dashboard: as it is now, or at the given
//                             device->screen transform (rows of a 3x4). The dashboard not seen yet
//                             this run: "ok waiting for the dashboard to open" (it goes on when it does)
//   unpin <screen|all>
//   get <screen>  -> "ok x y z  xx xy xz  yx yy yz  zx zy zz  width height curve pin
//                     [12 numbers: device->screen, when pinned]"   (pin: none|left|right|head|dashboard)
//   screens       -> "ok <count> <index>:<pixels w>x<h>:<metres> ..."
//   head          -> "ok x y z yaw"
//   recentre [<screen> <degrees>] -> "ok <moved> x y z yaw"   the room's panels in one piece round where your head
//                    is now (yours in x y z yaw): that screen where the layout has it round you (vrrecentre.cpp)
//   reach         -> "ok lx ly lz rx ry rz"   where the left and the right hand controller are
//                    (metres, as head); an error while either isn't tracked or a game runs
//   universe      -> "ok <id> room|temporary|unknown"   SteamVR's universe now (universefix.h)
//   arrangedfrom [<x> <y> <z> <degrees>] -> "ok x y z yaw"   where the screens were last arranged from, as
//                    head says a pose: set by a reset or told by ft-layout, which saves an arrangement
//                    relative to it, and carried with the room's panels since (vrarrangedfrom.cpp)
//   visibility always|dashboard|gesture|toggle
//   wrist <degrees>           a pinned screen shows while you see its front within this
//   gesture <left|right> <degrees>   the gesture mode: look within this of that controller
//   hide | show | toggle      the manual switch (see g_manual); a hide lasts through a VR game (hidekeep.h)
//   hide brief                a gaze calibration's hide, till its close: a game that starts or ends lets go of it
//   conceal <screen|all> | reveal <screen|all>   a screen hidden on its own, whatever the mode
//   concealed     -> "ok [<screen> ...]"   the screens hidden on their own
//   controllers always|outside_games|dashboard   when controllers' lasers work the screens
//   steamvrmode <gamepad 0|1> <theater app id|0> 0 [<steam page in theater 0|1> [<game in theater app id|0> [<hands>]]]   ft-dashpatch:
//                             SteamVR's controllers in Gamepad mode, the Steam game in a theater window
//                             (on change and every second; older than 5 s it lapses), a number nobody
//                             reads any more (it said the Gamepad mode was the pill's, while that was
//                             SteamVR's), and whether SteamVR shows Steam's own
//                             page in its theater (Steam's windows then Steam's: vrsteamwin.cpp), and the
//                             game whose frame SteamVR's theater shows (a lent app's comes back when it
//                             leaves: gstheater.h); hands: 1 the left and 2 the right controller in
//                             SteamVR's own gamepad mode, 4 SteamVR's laser on (the gamepad pill says)
//   gamepadpill   -> "ok over <panel> shown <panel> pad <panel> ours 0|1 lasers 0|1 hover 0|1"   the
//                    gamepad pill and gamepad mode (0: none; ours: the mode is on or starting)
//   padmode off [<why>]  -> "ok off|not on"   gamepad mode for a panel ends (the input relay: both
//                    grips squeezed, the mouse used; vrgamepad.cpp)
//   ingames hide|visible      during a VR game, "always" acts like "only with the dashboard"
//                             (hide), or stays as it is (visible)
//   up                        the pointer helper: the mouse's left button came up. If SteamVR
//                             hasn't delivered that release to one of our overlays within
//                             ~100 ms (it landed on something else), KWin gets it anyway
//   state         -> "ok <mode> <manual 0|1> <wrist deg> <gesture hand> <gesture deg>
//                     <controllers> <game running 0|1> <ingames> <switch changes>"
//   spin next|prev|<degrees>  turn every panel in the room about your head (see the lazy
//                             susan) -> "ok <degrees turned>"
//   spin to <N>               ...the short way, so panel N comes to straight ahead and gets
//                             typing -> "ok <degrees>", "error pinned", "error not in the room"
//   shift <dx> <dz> <degrees>  every panel in the room moves on the floor: turned that much to
//                             the left about the floor's middle, then moved that many metres
//                             (you moved yourself through a shared room) -> "ok <panels moved>"
//   shift back                every shift so far undone (you left the room) -> "ok <panels moved>"
//   front <N>                 panel N gets typing and its window becomes KWin's active one,
//                             where it is (as when a spin brings it to the front)
//   wallpaper on|off          stereo wallpaper (wallimage.h): on reads Display Settings' left.ppm and
//                             right.ppm again -> "ok wallpaper <w>x<h>", "error <why>"; off -> "ok wallpaper off"
//   cutouts on|off|state      hand cutouts (see handcut.h) -> "ok <on|off> <ready|idle|unavailable>
//                             <last composite ms> ms, predict <on|off> lead <ms> ms; ...; room view <on|off> (<why>)"
//   cutouts roomview auto|on|off   cut only with Room View on: detected (roomview.h), or forced
//   cutouts predict on|off    move the hands ahead along their velocity (on by default)
//   cutouts lead <ms>         ...to this long after now: about when the frame is on the displays
//   cutouts matte circle|mesh|capsules   a round hole per hand, the hand-shaped matte, or ft-hands' capsules
//   cutouts margin <deg> [<motion ms> [<motion max deg>]]   the matte's margin around the hand
//   cutouts shift off|"<dist>:<yaw>,<pitch> ..."   the per-distance correction (degrees; off by default)
//   hands <L> <R> <allowed>   the pointer helper: each side hand|controller|off, hand input allowed 0|1
//                             (on change and every second; older than 3 s it lapses)
//   ray <L> <R>               the pointer helper: that side's hand ray is up 0|1 (on change and every
//                             second, older than 3 s it lapses)
//   typing <L> <R>            the pointer helper: typing holds that side's hand back 0|1 (no pokes,
//                             near grabs or "grab that"); on change and every second, older than 3 s it lapses
//   handinput on|off|force|state   near hand input: on follows the helper's word, force ignores it
//                             -> "ok <mode> <left state> <right state>; <counts>"
//   palmmenu on|off|state      the palm menu (HANDS_PALM_MENU) -> "ok <on|off>; <left> <right>; <counts>"
//   grabthat on|off|state      "grab that" (HANDS_GRAB_THAT) -> "ok <on|off>; <left> <right>; <counts>; <panels that came>"
// Floating windows (from ft-floatd; <screen> is the spare output's number, after the screens):
//   float <screen> <metres per pixel> <x> <y> <w> <h> <title>   the window's rectangle in the
//                             buffer and its title bar's height (pixels); shows the panel
//   unfloat <screen>          hides it
//   pose <screen> <12 numbers>  its place in the room (rows of a 3x4, standing universe)
//   sub <screen> <k> <x> <y> <w> <h> | sub <screen> <k> off   popup or dialog k over it
//   minimized <screen> 0|1
//   carry <screen>            the window's own title bar was pressed (an app that draws its
//                             own): carry the panel with the pressing laser until the release
// Window drag (windowdrag.h):
//   windowdrag <mod> <left> <right> <middle>   Frametop Settings: the modifier (meta|alt|off) and what each
//                             button does with it held (move|resize|none)
//   appkeys <screen>|0        from ft-floatd: the app floating there has Super for itself, clicks and the
//                             wheel over it too (every second; older than 3 s it lapses)
//   pulled <screen> <fx> <fy> <seq>   ft-layout window pull <...> <seq>: the window pulled off a PC's display
//                             is on panel <screen>, held at fx, fy of it (0 to 1): the laser that pulled it carries it on
// (size <screen> <w> <h> and key <code> <value> are handled in compositor.c.) Screens are
// numbered from 1 here, like everywhere the user sees them. "screens" and "all" leave out
// floating windows.
void ft_vr_command(const char *cmd, char *reply, int size) {
    if (!g_vr) return (void)std::snprintf(reply, size, "error no SteamVR (--no-vr)");
    RefreshPoses();
    vrcmd::Cmd parsed;  // the command's verb and arguments (vrcmd.h)
    const vrcmd::Verb verb = vrcmd::Parse(cmd, parsed);
    // Each group of commands has its own function (above), and vrcmd::GroupOf says which.
    switch (vrcmd::GroupOf(verb)) {
    case vrcmd::PanelGroup: return PanelCommand(verb, parsed, cmd, reply, size);
    case vrcmd::ReadoutGroup: return ReadoutCommand(verb, parsed, cmd, reply, size);
    case vrcmd::VisibilityGroup: return VisibilityCommand(verb, parsed, cmd, reply, size);
    case vrcmd::HelperWordGroup: return HelperWordCommand(verb, parsed, cmd, reply, size);
    case vrcmd::HandFeatureGroup: return HandFeatureCommand(verb, parsed, cmd, reply, size);
    case vrcmd::CutoutsGroup: return CutoutsCommand(verb, parsed, cmd, reply, size);
    case vrcmd::FloatGroup: return FloatCommand(verb, parsed, cmd, reply, size);
    case vrcmd::TileGroup: return TileCommand(verb, parsed, cmd, reply, size);
    case vrcmd::SpinGroup:
        if (verb == vrcmd::Recentre) return RecentreCommand(parsed, reply, size);
        if (verb == vrcmd::ArrangedFrom) return ArrangedFromCommand(parsed, reply, size);
        if (verb != vrcmd::Spin) return ShiftCommand(verb, parsed, reply, size);
        SpinCommand(cmd + 5, reply, size);
        return;
    case vrcmd::NoGroup: break;
    }
    std::snprintf(reply, size, "error unknown command");
}
