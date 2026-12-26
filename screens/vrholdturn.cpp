// A controller's stick while it holds a panel: turning it (holdturn.h), and its click, which isn't one.
// SteamVR gives a click of the stick as a right click, and its release let the panel go (user, 2026-12-26).
#include "vrpanel.h"
#include "holdturn.h"

#include <cstring>
#include <map>
#include <string>

namespace ftvr {

namespace {

holdturn::Stick g_stick;
vr::TrackedDeviceIndex_t g_holder = kNone;   // the controller whose stick we asked the relay for
int64_t g_askedMs = -1, g_turnedMs = -1;
constexpr int64_t kAskMs = 500;              // asked for again this often (holdstick.py's LAPSE is 2 s)
std::map<vr::TrackedDeviceIndex_t, uint32_t> g_dropped;   // buttons pressed while holding: their releases go nowhere either

// Carried by `dev`'s left button, on its bar or its title bar.
bool HeldBy(const Screen &s, vr::TrackedDeviceIndex_t dev) {
    return s.drag == Drag::Move && !s.toggleCarry && s.dragDevice == dev && (s.barCarry || s.titleCarry);
}

// ...and its stick turns it: a controller's (a hand's ray keeps it facing you), and only that panel
// (not Move All Windows, nor one on the tiles' wall, which snaps back to the wall's angle).
bool Turns(int index, const Screen &s) {
    return s.drag == Drag::Move && !s.toggleCarry && !s.layoutHeld && !s.turning && !s.dragFacing &&
           IsHandController(s.dragDevice) && !TileAnchored(index);
}

void Ask(vr::TrackedDeviceIndex_t dev, int64_t now) {
    if (dev == g_holder && (dev == kNone || now - g_askedMs < kAskMs)) return;
    if (dev != g_holder) g_stick = {}, g_turnedMs = now;
    g_holder = dev, g_askedMs = now;
    const std::string side = dev == kNone ? "off" : HandName(dev);
    if (side != "none") SendRelay("holdstick " + side);   // (a controller with no hand: no stick to ask for)
}

}  // namespace

bool HoldClick(const vr::VREvent_t &ev) {
    if (ev.eventType != vr::VREvent_MouseButtonDown && ev.eventType != vr::VREvent_MouseButtonUp) return false;
    const uint32_t button = ev.data.mouse.button;
    const vr::TrackedDeviceIndex_t dev = ev.trackedDeviceIndex;
    if (button == vr::VRMouseButton_Left) return false;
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

bool HoldTurnsNow(vr::TrackedDeviceIndex_t dev) {
    return dev != kNone && dev == g_holder && holdturn::Sideways(g_stick, NowMs());
}

void HoldStickWord(const char *words) {
    holdturn::Stick s;
    if (g_holder == kNone || !holdturn::Parse(words, &s) || std::strcmp(HandName(g_holder), s.right ? "right" : "left")) return;
    s.atMs = NowMs();
    g_stick = s;
}

void UpdateHoldTurn() {
    Screen *held = nullptr;
    for (auto &[i, s] : g_screens)
        if (Turns(i, s)) {
            held = &s;
            break;
        }
    const int64_t now = NowMs();
    Ask(held ? held->dragDevice : kNone, now);
    if (!held) return;
    const double turn = holdturn::Turn(g_stick, now, double(now - g_turnedMs) * 1e-3);
    g_turnedMs = now;
    Mat d;
    if (turn == 0 || !DevicePose(held->dragDevice, &d)) return;
    held->dragRel = Mul(Inverse(d), holdturn::Turned(Mul(d, held->dragRel), turn));
}

}  // namespace ftvr

void ft_vr_hold_stick(const char *words) {
    if (ftvr::g_vr) ftvr::HoldStickWord(words);
}
