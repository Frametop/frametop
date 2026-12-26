// A panel a controller holds by its bar or title bar, and the controller's other buttons: the grip squeezed
// as well turns it in place (holdturn.h), and a click of the stick does nothing. SteamVR gives that click as
// a right click, and its release let the panel go (user, 2026-12-26).
//   A turning panel leaves the laser, so the trigger's release may come anywhere: a bar's is caught by
// BarClaims, a title bar's here (HoldClick), and UpdateHoldTurn lets go.
#include "vrpanel.h"
#include "holdturn.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <string>

namespace ftvr {

namespace {

holdturn::Grip g_grip;
holdturn::Turn<Mat> g_turn;
vr::TrackedDeviceIndex_t g_holder = kNone;   // the controller whose grip we asked the relay for
int g_turning = -1;                          // the panel it turns now
bool g_leftLaser = false;                    // it was turned in this hold: the laser may be off it
vr::TrackedDeviceIndex_t g_letGo = kNone;    // a title bar's release came off its panel, from this controller
int64_t g_askedMs = -1, g_stepMs = -1;
constexpr int64_t kAskMs = 500;              // asked for again this often (holdgrip.py's LAPSE is 2 s)
constexpr double kReach = 0.3;               // m past the panel's edges the held point may be: its bar
std::map<vr::TrackedDeviceIndex_t, uint32_t> g_dropped;   // buttons pressed while holding: their releases go nowhere either

// Carried by `dev`'s left button, on its bar or its title bar.
bool HeldBy(const Screen &s, vr::TrackedDeviceIndex_t dev) {
    return s.drag == Drag::Move && !s.toggleCarry && s.dragDevice == dev && (s.barCarry || s.titleCarry);
}

// The controller (not a hand's ray: that keeps a panel facing you) that holds this one, or has pressed its
// bar and may be about to: kNone if none does, or it can't be turned (Move All Windows, a panel glued to
// another, or one on the tiles' wall, which snaps back to the wall's angle).
vr::TrackedDeviceIndex_t Holder(int index, const Screen &s) {
    const bool waits = s.barPressMs >= 0 && s.drag == Drag::None;
    const vr::TrackedDeviceIndex_t dev = waits ? s.barPressDevice : s.dragDevice;
    if (!waits && (s.drag != Drag::Move || s.toggleCarry || s.layoutHeld || s.dragFacing)) return kNone;
    return s.glueTo < 0 && !TileAnchored(index) && IsHandController(dev) && !HandRay(dev) ? dev : kNone;
}

void Ask(vr::TrackedDeviceIndex_t dev, int64_t now) {
    if (dev == g_holder && (dev == kNone || now - g_askedMs < kAskMs)) return;
    if (dev != g_holder) g_grip.Reset(), g_leftLaser = false;
    g_holder = dev, g_askedMs = now;
    const std::string side = dev == kNone ? "off" : HandName(dev);
    if (side != "none") SendRelay("holdgrip " + side);   // (a controller with no hand: no grip to ask for)
}

void Begin(int index, Screen &s, int64_t now) {
    Mat p, l;
    if (!ScreenPose(s, &p) || !LaserPose(s.dragDevice, &l)) return;
    // the point it's held by: where the laser meets it (off it: its centre)
    double x = 0, y = 0, pivot[3];
    if (!RayOnPlane(p, l, &x, &y) || std::fabs(x) > s.metres / 2 + kReach || std::fabs(y) > s.heightMetres() / 2 + kReach) x = y = 0;
    for (int k = 0; k < 3; ++k) pivot[k] = p.m[k][0] * x + p.m[k][1] * y + p.m[k][3];
    g_turn.Begin(p, pivot, holdturn::AimOf(l));
    g_turning = index, g_stepMs = now, g_leftLaser = true;
    s.turning = true;   // (UpdateDrag leaves it to us)
    vr::VRSystem()->TriggerHapticPulse(s.dragDevice, 0, 1500);
    std::printf("screen %d: turned with the grip\n", index + 1);
}

// The carry goes on from how the panel is now.
void End(Screen &s) {
    Mat d, p;
    if (DevicePose(s.dragDevice, &d) && ScreenPose(s, &p)) s.dragRel = Mul(Inverse(d), p);
    s.turning = false;
    g_turning = -1;
}

void LetGo(vr::TrackedDeviceIndex_t dev, void (*handle)(const struct ft_event *, void *), void *data) {
    for (auto &[i, s] : g_screens)
        if (s.dragDevice == dev) s.titleCarry = false;
    EndDragsBy(dev);
    ReleaseAwayBy(dev, vr::VRMouseButton_Left, handle, data);
}

}  // namespace

bool HoldClick(vr::VROverlayHandle_t overlay, const vr::VREvent_t &ev) {
    if (ev.eventType != vr::VREvent_MouseButtonDown && ev.eventType != vr::VREvent_MouseButtonUp) return false;
    const uint32_t button = ev.data.mouse.button;
    const vr::TrackedDeviceIndex_t dev = ev.trackedDeviceIndex;
    if (button == vr::VRMouseButton_Left) {
        if (ev.eventType != vr::VREvent_MouseButtonUp || !g_leftLaser || dev != g_holder) return false;
        for (auto &[i, s] : g_screens) {
            const auto own = s.All();
            if (HeldBy(s, dev) && s.titleCarry && std::find(own.begin(), own.end(), overlay) == own.end()) return g_letGo = dev, true;
        }
        return false;
    }
    uint32_t &dropped = g_dropped[dev];
    if (ev.eventType == vr::VREvent_MouseButtonUp) {
        const bool ours = dropped & button;
        dropped &= ~button;
        return ours;
    }
    bool holds = BarHeldBy(dev);
    for (auto &[i, s] : g_screens) holds = holds || HeldBy(s, dev);
    if (holds) dropped |= button;
    else dropped &= ~button;
    return holds;
}

void HoldGripWord(const char *words) {
    bool right, down;
    if (g_holder == kNone || !holdturn::Parse(words, &right, &down) || std::string(HandName(g_holder)) != (right ? "right" : "left")) return;
    g_grip.Said(down, NowMs());
}

void UpdateHoldTurn(void (*handle)(const struct ft_event *, void *), void *data) {
    if (g_letGo != kNone) LetGo(g_letGo, handle, data), g_letGo = kNone;
    const int64_t now = NowMs();
    int index = -1;
    vr::TrackedDeviceIndex_t dev = kNone;
    for (auto &[i, s] : g_screens)
        if ((dev = Holder(i, s)) != kNone) {
            index = i;
            break;
        }
    Ask(dev, now);
    if (const auto it = g_screens.find(g_turning); it == g_screens.end() || !it->second.turning) g_turning = -1;   // (let go, or gone)
    else if (g_turning != index) End(it->second);   // (still held, and no longer one to turn)
    if (index < 0) return;
    Screen &s = g_screens.at(index);
    const bool turns = g_grip.Turns(now);
    if (g_turning < 0) {
        if (!turns) return;
        if (s.drag == Drag::None) BarCarry(s, "the grip");   // (its bar's press still waited)
        if (s.drag == Drag::Move && !s.turning) Begin(index, s, now);
        return;
    }
    if (!turns) return End(s);
    Mat l;
    if (LaserPose(s.dragDevice, &l)) SetAbsolute(s, g_turn.Step(holdturn::AimOf(l), double(now - g_stepMs) * 1e-3));
    g_stepMs = now;
}

}  // namespace ftvr

void ft_vr_hold_grip(const char *words) {
    if (ftvr::g_vr) ftvr::HoldGripWord(words);
}
