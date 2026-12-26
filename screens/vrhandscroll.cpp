// A hand's three-finger scroll on the panel its laser is on (handscroll.h). The hand controller driver or
// the pointer helper sends it ("handscroll", ft_vr_hand_scroll) and moves the virtual stick too, which scrolls
// Steam's and SteamVR's panels; on Frametop's own, SteamVR's scroll events from that hand are dropped. Not
// while something's carried or a button is held (the wheel pushes and tears off then) or Meta is held (it
// scales a window): those keep SteamVR's.
#include "vrpanel.h"
#include "handscroll.h"

#include <cstdio>
#include <iterator>
#include <map>

namespace ftvr {

namespace {

constexpr int64_t kAfterMs = 300;   // SteamVR's scroll events keep coming this long after the hand lets go

handscroll::Scroll g_scroll;
vr::TrackedDeviceIndex_t g_device = kNone;   // the hand's
int g_id = -1;            // the last scroll's number (the sender's count)
int g_on = -1;            // the panel it scrolls (-1: none of ours, SteamVR's scroll)
bool g_leave = false;     // the laser left that panel during the fling: KWin hears after it
int64_t g_endMs = -kAfterMs;
std::map<vr::TrackedDeviceIndex_t, int> g_laserOn;   // the panel each hand's laser is on

int PanelFor(vr::TrackedDeviceIndex_t dev) {
    // The helper shares its laser with the mouse. Use the wheel's focus and carry checks,
    // including app panels whose overlay keys are chosen by the app.
    if (OurPointer(dev) > 0)
        return !g_meta && g_mouseDevice == dev && ft_vr_mouse_panel() >= 0 ? ft_vr_mouse_screen() : -1;
    const auto at = g_laserOn.find(dev);
    if (at == g_laserOn.end() || g_paused || g_press.buttons || g_press.torn || g_meta) return -1;
    const auto it = g_screens.find(at->second);
    if (it == g_screens.end() || !it->second.visible || it->second.titleCarry || it->second.drag != Drag::None) return -1;
    return at->second;
}

void Finish(void (*handle)(const struct ft_event *, void *), void *data) {
    g_scroll.Stop();
    if (g_leave && handle && g_screens.count(g_on)) {
        ft_event e{};
        e.type = FT_LEAVE, e.screen = g_on;
        handle(&e, data);
    }
    g_leave = false;
}

}  // namespace

bool HandScrollEvent(int index, const vr::VREvent_t &ev, void (*handle)(const struct ft_event *, void *), void *data) {
    const auto dev = ev.trackedDeviceIndex;
    if (ev.eventType == vr::VREvent_FocusLeave) {
        for (auto it = g_laserOn.begin(); it != g_laserOn.end();)
            it = it->second == index && (it->first == dev || dev >= vr::k_unMaxTrackedDeviceCount) ? g_laserOn.erase(it) : std::next(it);
    } else if (FrametopHand(dev)) {
        g_laserOn[dev] = index;
    }
    if (ev.eventType == vr::VREvent_MouseButtonDown) {
        if (g_scroll.Flinging()) g_leave = false, Finish(handle, data);   // a press stops it, and puts the pointer there
        return false;
    }
    if (dev != g_device) return false;
    if (OurPointer(dev) > 0 && !HandRay(dev) && ev.eventType == vr::VREvent_MouseMove) {
        // The mouse or gaze has the shared pointer back. Let it move immediately.
        g_leave = false;
        Finish(handle, data);
        g_on = -1;
        return false;
    }
    if (ev.eventType == vr::VREvent_ScrollDiscrete || ev.eventType == vr::VREvent_ScrollSmooth)
        return g_on == index && (g_scroll.Held() || NowMs() - g_endMs < kAfterMs);
    // A fling goes on where it began, though the laser is the hand's again: KWin scrolls under its pointer.
    if (g_on != index || !g_scroll.Flinging()) return false;
    if (ev.eventType == vr::VREvent_FocusLeave) return g_leave = true;
    if (ev.eventType == vr::VREvent_MouseMove) return g_leave = false, true;
    return false;
}

void UpdateHandScroll(void (*handle)(const struct ft_event *, void *), void *data) {
    if (g_on < 0) return;
    const auto it = g_screens.find(g_on);
    if (it == g_screens.end() || !it->second.visible || g_paused) {
        Finish(handle, data);
        g_on = -1;
        return;
    }
    double dx, dy;
    if (g_scroll.Take(double(NowMs()) * 1e-3, &dx, &dy)) {
        it->second.inputMs = it->second.useMs = NowMs();
        ft_event e{};
        e.type = FT_SCROLL, e.screen = g_on, e.dx = dx, e.dy = dy;
        handle(&e, data);
    }
    if (g_leave && !g_scroll.Flinging()) Finish(handle, data);
}

}  // namespace ftvr

using namespace ftvr;

// "handscroll DEVICE ID X Y SPEED" while a hand's pinch scrolls (metres since it began), "handscroll DEVICE ID
// end" as it lets go: both senders use pointer/driver/hands/scrolllink.h.
void ft_vr_hand_scroll(const char *words) {
    unsigned dev;
    int id, n = 0;
    double x, y, rate;
    if (!g_vr) return;
    if (std::sscanf(words, "%u %d %lf %lf %lf", &dev, &id, &x, &y, &rate) == 5) {
        if (!HandRay(dev)) return;
        if (dev != g_device || id != g_id) {
            g_scroll.Stop();
            g_device = dev, g_id = id, g_leave = false, g_on = PanelFor(dev);
        }
        if (g_on >= 0) g_scroll.Word(id, x, y, rate, double(NowMs()) * 1e-3);
    } else if (std::sscanf(words, "%u %d end%n", &dev, &id, &n) == 2 && n && dev == g_device && id == g_id) {
        g_scroll.End(id);
        g_endMs = NowMs();
    }
}
