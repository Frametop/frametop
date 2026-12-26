// Carrying a panel without holding its bar (from vr.cpp, 2026-11-26): carry_toggle (the input relay's
// "carry toggle", Meta+A) carries the panel under the 3D mouse on its ray, and carry-all (CarryFollow)
// takes every other panel along. While it lasts the keyboard steers it (ft_vr_carry_key): Tab goes to
// the next panel, Enter or a click lets go, Esc or Backspace puts everything back (CarryUndoAll), and
// Space levels it, faces it to you on a double tap, or, held, locks it to your head. The wheel pushes it
// (CarryWheel, ft_vr_carry_wheel). What vr.cpp and the commands (vrcommand.cpp) use of it is in
// vrcarry.h (the panels' events' ModCarry, CarryScroll and CarryClick in vrpanel.h); what it uses of
// vr.cpp is in vrpanel.h.
#include "vrpanel.h"
#include "vrcarry.h"

#include <linux/input-event-codes.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <vector>

namespace ftvr {

// carry_toggle's carry-all (user, 2026-11-01: "while in carry mode, all floating screens, windows, and
// the cursor's origin all follow the user's head"; then "default to only moving the carried window ...
// have additional four-finger taps toggle carry-all mode"): the other panels in the room (not pinned) keep their
// place in a frame at the eyes facing the way the head does, without its roll, as the pointer helper's
// head follow does with no leash ("follow carry on"), which carries the cursor and so the carried panel;
// Ctrl's plane and Alt's centre move with the frame too. Panels held otherwise meanwhile stay where they
// are taken (their place in the frame from there). It ends with the carry, or the next tap.
static struct CarryFollow {
    bool on = false;
    Mat frame{};                  // the frame last tick
    std::map<int, Mat> rel;       // panel -> its pose in the frame
    bool lockOnly = false;        // Space held: only the carried panel (and the cursor) follow (CarrySpaceHold)
} g_carryFollow;

bool CarryAllOn() { return g_carryFollow.on; }
bool CarryAllHas(int panel) { return g_carryFollow.on && g_carryFollow.rel.count(panel); }   // (carry-all moves it)

// carry_toggle (the input relay's "carry toggle", Meta+A: the touchpad's four-finger tap; user,
// 2026-10-31): the panel under the 3D mouse (none: the one nearest straight ahead of the eyes) is
// carried by its ray until a click or Enter (Esc or Backspace: put back, CarryUndoAll), UpdateToggleCarry;
// the wheel pushes it, Push. The click doesn't reach the desktop. Another tap meanwhile turns carry-all
// on or off (CarryFollow).
static uint32_t g_carryClicks = 0;  // VRMouseButton bits whose release a carry's click keeps too
static vr::TrackedDeviceIndex_t g_carryClickDev = kNone;  // the device that clicked them

bool CarryLetGo(const char *by) {
    for (auto &[i, s] : g_screens)
        if (s.toggleCarry) {
            std::printf("screen %d: carry_toggle: let go (%s)\n", i + 1, by);
            FinishDrag(s, i), ForgetIfPlacedFar(i, s);
            return true;
        }
    return false;
}


static bool FollowFrame(Mat *out) {
    Mat head;
    if (!DevicePose(vr::k_unTrackedDeviceIndex_Hmd, &head)) return false;
    const double ahead[3] = {head.m[0][3] - head.m[0][2], head.m[1][3] - head.m[1][2], head.m[2][3] - head.m[2][2]};
    *out = FacingPose(ahead, head);
    for (int k = 0; k < 3; ++k) out->m[k][3] = head.m[k][3];
    return true;
}

// others: carry-all (the other panels too), or Space held's head lock (the carried panel only); carry-all
// over a head lock takes the others in.
static void CarryFollowStart(int carried, bool others = true) {
    CarryFollow &f = g_carryFollow;
    if (f.on && (!f.lockOnly || !others)) return;
    if (!f.on) {
        if (!FollowFrame(&f.frame)) return;
        f.on = true, f.rel.clear();
        // with the point held, so the cursor stays on it as its origin goes to the eye
        const auto c = g_screens.find(carried);
        Mat p;
        char msg[96] = "follow carry on";
        if (c != g_screens.end() && ScreenPose(c->second, &p)) {
            const Mat g = Mul(p, c->second.carryMode == 2 ? Identity() : c->second.carryGrab);
            std::snprintf(msg, sizeof msg, "follow carry on %.4f %.4f %.4f", g.m[0][3], g.m[1][3], g.m[2][3]);
        }
        SendPointer(msg);
    }
    f.lockOnly = !others;
    if (!others) return (void)std::printf("carry_toggle: head lock on (Space held)\n");
    const Mat inv = Inverse(f.frame);
    for (auto &[i, s] : g_screens) {
        Mat p;
        if (i == carried || !s.visible || s.pinned != kNone || !ScreenPose(s, &p)) continue;
        f.rel[i] = Mul(inv, p);
        SpinForget(i);
    }
    std::printf("carry_toggle: carry-all on: %zu other panels follow the head\n", f.rel.size());
}

void CarryFollowEnd() {
    CarryFollow &f = g_carryFollow;
    if (!f.on) return;
    bool screens = false;
    for (const auto &[i, rel] : f.rel) {
        SpinForget(i);
        const auto it = g_screens.find(i);
        if (it != g_screens.end() && it->second.Desktop()) screens = true;
    }
    if (screens) ArrangeDesktopSoon();   // KWin's outputs follow where the screens are
    f.on = f.lockOnly = false, f.rel.clear();
    SendPointer("follow carry off");
    std::printf("carry_toggle: carry-all off: the panels stay in the room\n");
}


// Space held past kSpaceHoldMs while carrying (user, 2026-11-01: "hold spacebar to headlock the carried
// panel (same as carry-all mode but single-panel). release spacebar to drop the headlock"): the carried
// panel and the cursor follow the head, as in carry-all, till Space comes up (ft_vr_carry_key). A
// shorter press is Space's tap (CarrySpace, on the release).
constexpr int64_t kSpaceHoldMs = 300;
static int64_t g_spaceDownMs = -1;   // Space down during a carry since (-1: up)
static bool g_spaceLock = false;     // ... and it has locked the panel to the head
static void CarrySpaceHold() {
    if (g_spaceDownMs < 0 || g_spaceLock || NowMs() - g_spaceDownMs < kSpaceHoldMs) return;
    for (auto &[i, s] : g_screens)
        if (s.toggleCarry) {
            g_spaceLock = true;
            if (!g_carryFollow.on) CarryFollowStart(i, false);
            return;
        }
}

// A window gone from the desktop to floating is carried at once ("carry take N", from ft-floatd with
// Input Settings' carry_on_float on, off by default; user,
// 2026-11-01: "auto-engage carry mode when a window transitions from desktop to floating"), as a tap
// takes a panel (CarryTake: by its centre, the cursor sent there), once its panel shows, ft-floatd has
// placed it and no button is held (the release of the title bar's button would end it), within
// kCarryPendingMs; not if a carry is on, or anything holds it.
static bool CarryTake(Screen &s, int i, vr::TrackedDeviceIndex_t dev);
static void NoteCarryUndo();
constexpr int64_t kCarryPendingMs = 3000, kCarryPendingSettleMs = 250;
static struct {
    int panel = -1;
    int64_t until = 0;
} g_carryPending;
void CarryTakeSoon(int panel) { g_carryPending = {panel, NowMs() + kCarryPendingMs}; }
void CarryTakeCancel() { g_carryPending.panel = -1; }
static void CarryPendingTake() {
    if (g_carryPending.panel < 0) return;
    const int64_t now = NowMs();
    if (now > g_carryPending.until) return void(g_carryPending.panel = -1);
    const auto it = g_screens.find(g_carryPending.panel);
    if (it == g_screens.end()) return void(g_carryPending.panel = -1);
    Screen &s = it->second;
    Mat p;
    if (now < g_carryPending.until - kCarryPendingMs + kCarryPendingSettleMs || !s.visible || !s.floatOn || g_press.buttons ||
        g_mouseDevice == kNone || !ScreenPose(s, &p))
        return;
    g_carryPending.panel = -1;
    for (const auto &[i, o] : g_screens)
        if (o.toggleCarry) return;
    if (s.drag != Drag::None || s.titleCarry || g_handInput.heldByHand(it->first)) return;
    NoteCarryUndo();
    if (CarryTake(s, it->first, g_mouseDevice)) std::printf("screen %d: carry_toggle: carried (floated just now)\n", it->first + 1);
}

void UpdateCarryFollow() {
    CarrySpaceHold();
    CarryPendingTake();
    CarryFollow &f = g_carryFollow;
    if (!f.on) return;
    Screen *c = nullptr;
    for (auto &[i, s] : g_screens)
        if (s.toggleCarry) c = &s;
    if (!c) return CarryFollowEnd();
    Mat F;
    if (!FollowFrame(&F)) return;
    const Mat delta = Mul(F, Inverse(f.frame)), inv = Inverse(F);
    f.frame = F;
    for (auto it = f.rel.begin(); it != f.rel.end();) {
        const auto sit = g_screens.find(it->first);
        if (sit == g_screens.end() || sit->second.pinned != kNone) {
            it = f.rel.erase(it);
            continue;
        }
        Screen &o = sit->second;
        Mat p;
        if (o.drag != Drag::None || g_handInput.heldByHand(it->first)) {
            if (ScreenPose(o, &p)) it->second = Mul(inv, p);
        } else {
            SetAbsolute(o, Mul(F, it->second));
        }
        ++it;
    }
    if (c->carryMode == 1 || c->carryMode == 2) c->carryPlane = Mul(delta, c->carryPlane);
    {
        const Mat e = Mul(delta, Translation(c->carryEye[0], c->carryEye[1], c->carryEye[2]));
        for (int k = 0; k < 3; ++k) c->carryEye[k] = e.m[k][3];
    }
    if (c->carryMode == 2) {
        const Mat at = Mul(delta, Translation(c->carryAt[0], c->carryAt[1], c->carryAt[2]));
        for (int k = 0; k < 3; ++k) c->carryAt[k] = at.m[k][3];
    }
}

// The 3D mouse's carry takes panel s (index i) by its centre, as it is, and the cursor goes there
// (the helper's "aimat"; UpdateToggleCarry waits for it): Tab's next one, or a tap's off any panel.
static bool CarryTake(Screen &s, int i, vr::TrackedDeviceIndex_t dev) {
    Mat p, head;
    double eye[3], dir[3];
    if (!ScreenPose(s, &p) || !CarryRay(dev, eye, dir)) return false;
    StartDrag(s, Drag::Move, dev);
    if (s.drag != Drag::Move) return false;
    const double at[3] = {p.m[0][3], p.m[1][3], p.m[2][3]};
    s.toggleCarry = true, s.carryMode = g_ctrl ? 1 : g_alt ? 2 : 0, s.carryWaitUntil = NowMs() + 400, s.carryAims = 0;
    s.carryDist = std::sqrt((at[0] - eye[0]) * (at[0] - eye[0]) + (at[1] - eye[1]) * (at[1] - eye[1]) + (at[2] - eye[2]) * (at[2] - eye[2]));
    s.carryGrab = Identity(), s.carryPlane = p;
    for (int k = 0; k < 3; ++k) s.carryAt[k] = at[k], s.carryEye[k] = eye[k];
    s.carryTurn = DevicePose(vr::k_unTrackedDeviceIndex_Hmd, &head) ? Mul(Inverse(FacingPose(at, head)), p) : Identity();
    for (int k = 0; k < 3; ++k) s.carryTurn.m[k][3] = 0;
    g_carryFollow.rel.erase(i);
    char msg[96];
    std::snprintf(msg, sizeof msg, "aimat %.4f %.4f %.4f", at[0], at[1], at[2]);
    SendPointer(msg);
    return true;
}

// Tab, Shift+Tab while carrying (user, 2026-11-01): the carry goes to the next panel on the right (left)
// round the head, of those in the room (not pinned; in carry-all, in view), and the cursor to its centre;
// in carry-all the one let go follows the head with the others.
constexpr double kTabViewDeg = 50;
static void CarryCycle(int step) {
    int ci = -1;
    for (auto &[i, s] : g_screens)
        if (s.toggleCarry) ci = i;
    Mat F;
    if (ci < 0 || !FollowFrame(&F)) return;
    const Mat inv = Inverse(F);
    std::vector<std::pair<double, int>> order;   // (angle right of straight ahead, panel)
    for (auto &[i, s] : g_screens) {
        Mat p;
        if (!s.visible || s.pinned != kNone || !ScreenPose(s, &p)) continue;
        if (i != ci && (s.drag != Drag::None || g_handInput.heldByHand(i))) continue;
        const Mat l = Mul(inv, p);
        // carry-all: only those in view (user, 2026-11-01: "only panels you can see"), their centres
        // within kTabViewDeg of straight ahead
        if (i != ci && g_carryFollow.on &&
            -l.m[2][3] < std::cos(kTabViewDeg * M_PI / 180) * std::sqrt(l.m[0][3] * l.m[0][3] + l.m[1][3] * l.m[1][3] + l.m[2][3] * l.m[2][3]))
            continue;
        order.push_back({std::atan2(l.m[0][3], -l.m[2][3]), i});
    }
    std::sort(order.begin(), order.end());
    const int n = int(order.size());
    int pos = 0;
    while (pos < n && order[pos].second != ci) ++pos;
    if (pos == n || n < 2) return;
    const int next = order[((pos + step) % n + n) % n].second;
    Screen &old = g_screens[ci], &s = g_screens[next];
    const vr::TrackedDeviceIndex_t dev = old.dragDevice;
    std::printf("screen %d: carry_toggle: %s to screen %d\n", ci + 1, step > 0 ? "Tab" : "Shift+Tab", next + 1);
    FinishDrag(old, ci), ForgetIfPlacedFar(ci, old);
    Mat p;
    if (g_carryFollow.on && ScreenPose(old, &p)) g_carryFollow.rel[ci] = Mul(inv, p);
    CarryTake(s, next, dev);
}

// Off any panel, a tap carries the one nearest straight ahead of the eyes (user, 2026-11-01: "a
// four-finger tap with the cursor in no panel carries the panel closest to the user's centered gaze
// vector, and moves the cursor to its center"): of those in the room (not pinned) not held.
static int GazePanel() {
    Mat head;
    if (!DevicePose(vr::k_unTrackedDeviceIndex_Hmd, &head)) return -1;
    const double fwd[3] = {-head.m[0][2], -head.m[1][2], -head.m[2][2]};
    int best = -1;
    double bestCos = -2;
    for (auto &[i, s] : g_screens) {
        Mat p;
        if (!s.visible || s.pinned != kNone || s.drag != Drag::None || s.titleCarry || g_handInput.heldByHand(i) || !ScreenPose(s, &p)) continue;
        double to[3] = {p.m[0][3] - head.m[0][3], p.m[1][3] - head.m[1][3], p.m[2][3] - head.m[2][3]};
        const double n = std::sqrt(Dot3(to, to)) + 1e-9, cs = Dot3(to, fwd) / n;
        if (cs > bestCos) bestCos = cs, best = i;
    }
    return best;
}

void CarryToggle(char *reply, int size) {
    for (auto &[i, s] : g_screens)
        if (s.toggleCarry) {
            if (g_carryFollow.on && !g_carryFollow.lockOnly) CarryFollowEnd();
            else CarryFollowStart(i);
            return (void)std::snprintf(reply, size, "ok carry-all %s", g_carryFollow.on ? "on" : "off");
        }
    if (!g_vr || g_paused || g_mouseDevice == kNone) return (void)std::snprintf(reply, size, "error no 3D mouse yet");
    // the panel under the 3D mouse, else the one nearest the gaze; either way by its centre, the cursor
    // sent there (user, 2026-11-01: "update carry init so it always relocates the cursor to the center
    // of the panel")
    const auto it = g_screens.find(g_mouseScreen);
    Mat p;
    double u, v, dist, eye[3], dir[3];
    const bool on = it != g_screens.end() && it->second.visible && ScreenPose(it->second, &p) && CarryRay(g_mouseDevice, eye, dir) &&
                    RayOnSurface(it->second, p, RayMat(eye, dir), &u, &v, &dist);
    if (g_press.buttons || g_press.torn)   // (a title-bar or torn carry, or a drag, by a held button)
        return (void)std::snprintf(reply, size, "error a button is held");
    if (on && (it->second.drag != Drag::None || it->second.titleCarry || g_handInput.heldByHand(it->first)))
        return (void)std::snprintf(reply, size, "error the panel is held");
    if (on && it->second.pinned != kNone) return (void)std::snprintf(reply, size, "error the panel is pinned");
    const int i = on ? it->first : GazePanel();
    if (i < 0) return (void)std::snprintf(reply, size, "error no panel to carry");
    NoteCarryUndo();
    if (!CarryTake(g_screens[i], i, g_mouseDevice)) return (void)std::snprintf(reply, size, "error no pose");
    std::printf("screen %d: carry_toggle: carried (%s)\n", i + 1, on ? "under the 3D mouse" : "nearest the gaze");
    std::snprintf(reply, size, "ok carrying %d", i + 1);
}

// Space while carrying (user, 2026-11-01: "carrying one: levels from center. double-spacebar also
// changes angle to face the user's head. carrying all: both behave the same as for carrying one, but
// just applied to all panels"): the carried panel, and in carry-all the others it moves, each levelled
// about its centre (its bottom edge parallel to the floor), or with `face` (Space twice within
// kDoubleSpaceMs) also turned there to face the head.
constexpr int64_t kDoubleSpaceMs = 400;
static void CarrySpace(bool face) {
    Mat head, F;
    if (!DevicePose(vr::k_unTrackedDeviceIndex_Hmd, &head)) return;
    const bool frame = g_carryFollow.on && FollowFrame(&F);
    const Mat inv = frame ? Inverse(F) : Identity();
    int n = 0;
    bool screens = false;
    for (auto &[i, s] : g_screens) {
        Mat p, l;
        if (!s.visible || !ScreenPose(s, &p) || !(s.toggleCarry || CarryAllHas(i))) continue;
        if (!s.toggleCarry && (s.drag != Drag::None || s.titleCarry || g_handInput.heldByHand(i))) continue;
        const double at[3] = {p.m[0][3], p.m[1][3], p.m[2][3]};
        if (face) l = FacingPose(at, head);
        else if (!LevelledPose(p, Identity(), &l)) continue;
        ++n;
        if (s.toggleCarry) {
            CarrySet(s, l);
            continue;
        }
        SetAbsolute(s, l);
        SpinForget(i);
        if (frame) g_carryFollow.rel[i] = Mul(inv, l);
        if (s.Desktop()) screens = true;
    }
    if (screens) ArrangeDesktopSoon();
    std::printf("carry_toggle: %d panel(s) %s (Space%s)\n", n, face ? "facing you" : "levelled", face ? " twice" : "");
}

// Backspace or Esc while carrying (user, 2026-11-01: "agree with "backspace to undo""): the carry ends, and
// every panel it moved (the carried ones, Tab's, carry-all's, Space's) goes back to where it was and
// its size when it began (CarryToggle notes them).
struct CarryUndo {
    Mat pose;
};
static std::map<int, CarryUndo> g_carryUndo;

static void NoteCarryUndo() {
    g_carryUndo.clear();
    for (auto &[i, s] : g_screens) {
        Mat p;
        if (s.visible && s.pinned == kNone && ScreenPose(s, &p)) g_carryUndo[i] = {p};
    }
}

static void CarryUndoAll() {
    CarryLetGo("Backspace: back as it was");
    CarryFollowEnd();
    bool screens = false;
    for (const auto &[i, u] : g_carryUndo) {
        const auto it = g_screens.find(i);
        if (it == g_screens.end()) continue;
        Screen &s = it->second;
        if (s.pinned != kNone || s.drag != Drag::None || s.titleCarry || g_handInput.heldByHand(i)) continue;
        SetAbsolute(s, u.pose);
        SpinForget(i);
        if (s.Desktop()) screens = true;
    }
    if (screens) ArrangeDesktopSoon();
    g_carryUndo.clear();
}


// The wheel of the device that carries a carry_toggle carry pushes it (Push), whatever panel or control
// its ray is on (user, 2026-11-01: "if the carried panel ends up behind another panel, scroll events no
// longer reach it ... the interruption happens when the panel in front blocks the pointer"): true if it
// did.
// A bar's carry and Move All Windows' the same (the laser may be off its bar: the carry starts where the hand is when it's held),
// and a bar's press still waiting: the wheel makes it a move at once.
// (a sideways-only notch is taken but starts nothing: a waiting press stays a tap)
static bool CarryWheel(vr::TrackedDeviceIndex_t dev, double notches) {
    bool waits = false;
    for (auto &[i, s] : g_screens)
        if (s.barPressMs >= 0 && s.barPressDevice == dev) {
            waits = true;
            if (notches != 0) BarCarry(s, "the wheel");
        }
    for (auto &[i, s] : g_screens)
        if ((s.toggleCarry || (s.barCarry && s.drag == Drag::Move)) && s.dragDevice == dev) {
            if (!HoldTurnsNow(dev)) Push(s, notches);
            return true;
        }
    return waits;
}
bool CarryScroll(const vr::VREvent_t &ev) {
    return ev.eventType == vr::VREvent_ScrollDiscrete && CarryWheel(ev.trackedDeviceIndex, ev.data.scroll.ydelta);
}

// A press by the carrying device lets go of a carry_toggle carry: true if this event was that press,
// or its release, which the desktop doesn't get either.
bool CarryClick(const vr::VREvent_t &ev) {
    const uint32_t bit = ev.data.mouse.button;
    const bool same = ev.trackedDeviceIndex == g_carryClickDev;   // another device's button is its own
    if (ev.eventType == vr::VREvent_MouseButtonUp && same && (g_carryClicks & bit)) return g_carryClicks &= ~bit, true;
    if (ev.eventType != vr::VREvent_MouseButtonDown) return false;
    for (auto &[i, s] : g_screens)
        if (s.toggleCarry && s.dragDevice == ev.trackedDeviceIndex) {
            if (!same) g_carryClicks = 0, g_carryClickDev = ev.trackedDeviceIndex;
            g_carryClicks |= bit;
            return CarryLetGo("a click");
        }
    if (same) g_carryClicks &= ~bit;   // (a carry's release that went elsewhere: this press's release is its own)
    return false;
}

}  // namespace ftvr

using namespace ftvr;

// The input relay's wheel (compositor.c's "wheel", sent while the 3D mouse's laser is on a panel that
// isn't moving): during a carry it pushes the carried panel (CarryScroll), not that panel's window
// (user, 2026-11-01: "scrolling with a panel in front still doesn't work"). True if it did. The 3D
// mouse's own bar press or carry the same, in the ~100 ms before the relay hears ft_vr_mouse_screen()
// went -1 for it.
bool ft_vr_carry_wheel(int notches) {
    if (!g_vr) return false;
    for (auto &[i, s] : g_screens)
        if (s.toggleCarry) return Push(s, notches), true;
    return g_mouseDevice != kNone && OurPointer(g_mouseDevice) > 0 && CarryWheel(g_mouseDevice, notches);
}

bool ft_vr_carry_key(uint32_t code, int value) {
    static std::set<uint32_t> kept;  // presses the desktop didn't get: their releases don't go either
    const bool mod = code == KEY_LEFTCTRL || code == KEY_RIGHTCTRL || code == KEY_LEFTALT || code == KEY_RIGHTALT ||
                     code == KEY_LEFTSHIFT || code == KEY_RIGHTSHIFT;
    if (!mod && code != KEY_TAB && code != KEY_SPACE && code != KEY_ESC && code != KEY_BACKSPACE && code != KEY_ENTER && code != KEY_KPENTER)
        return false;
    if (value == 0 && code == KEY_SPACE && g_spaceDownMs >= 0) {
        // up: a head lock's end, or a tap (twice within kDoubleSpaceMs: facing too)
        static int64_t lastTap = -kDoubleSpaceMs;
        const int64_t now = NowMs();
        bool carrying = false;
        for (auto &[i, s] : g_screens) carrying |= s.toggleCarry;
        if (g_spaceLock) {
            if (g_carryFollow.on && g_carryFollow.lockOnly) CarryFollowEnd();
        } else if (carrying && now - lastTap < kDoubleSpaceMs) {
            CarrySpace(true), lastTap = -kDoubleSpaceMs;
        } else if (carrying) {
            CarrySpace(false), lastTap = now;
        }
        g_spaceDownMs = -1, g_spaceLock = false;
    }
    if (value == 0) return kept.erase(code) > 0;
    if (kept.count(code)) return true;
    Screen *c = nullptr;
    for (auto &[i, s] : g_screens)
        if (s.toggleCarry) c = &s;
    if (!c) return false;
    kept.insert(code);
    if (code == KEY_TAB) CarryCycle(g_shift ? -1 : 1);
    // (user, 2026-11-01: "let's have enter behave just like single click, and esc behave just like backspace")
    if (code == KEY_ENTER || code == KEY_KPENTER) CarryLetGo("Enter");
    if (code == KEY_ESC || code == KEY_BACKSPACE) CarryUndoAll();
    if (code == KEY_SPACE) g_spaceDownMs = NowMs();   // (its tap or hold: on the release, CarrySpaceHold)
    return true;
}
