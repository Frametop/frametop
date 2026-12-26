// Feed the panel scroll receiver the two lasers' messages without a running SteamVR.
#include "../vrpanel.h"

#include <cassert>
#include <cstdio>

namespace {
constexpr uint32_t pointer = 4, hand = 5;
constexpr int panel = 116;  // an app display
int64_t now = 1000;
bool ray = true;
double down = 0;

void Receive(const ft_event *e, void *) {
    assert(e->type == FT_SCROLL && e->screen == panel && e->dx == 0);
    down += e->dy;
}

void Frames(int count) {
    while (count--) {
        now += 11;
        ftvr::UpdateHandScroll(Receive, nullptr);
    }
}

bool Event(uint32_t dev, uint32_t type, int screen = panel) {
    vr::VREvent_t ev{};
    ev.trackedDeviceIndex = dev;
    ev.eventType = type;
    return ftvr::HandScrollEvent(screen, ev, Receive, nullptr);
}
}  // namespace

namespace ftvr {
std::map<int, Screen> g_screens;
Press g_press;
bool g_vr = true, g_paused = false, g_meta = false;
int64_t NowMs() { return now; }
bool FrametopHand(uint32_t dev) { return dev == hand; }
int OurPointer(uint32_t dev) { return dev == pointer ? 1 : -1; }
bool HandRay(uint32_t dev) { return FrametopHand(dev) || (ray && dev == pointer); }
}  // namespace ftvr

uint32_t g_mouseDevice = pointer;
int g_mouseScreen = panel;
int ft_vr_mouse_panel() { return g_mouseScreen; }
int ft_vr_mouse_screen() { return ftvr::g_press.buttons ? -1 : g_mouseScreen; }

int main() {
    ftvr::g_screens[panel].visible = true;
    // The helper's ray owns this panel. A stationary pinch beyond full stick travel settles.
    ft_vr_hand_scroll("4 1 0 0 1");
    Frames(2);
    ft_vr_hand_scroll("4 1 0 0.10 1");
    Frames(25);
    assert(down > 10 && Event(pointer, vr::VREvent_ScrollDiscrete));
    assert(!Event(hand, vr::VREvent_ScrollDiscrete));
    assert(!Event(pointer, vr::VREvent_ScrollDiscrete, panel + 1));
    const double stopped = down;
    ft_vr_hand_scroll("4 1 0 0.10 1");
    Frames(20);
    assert(down == stopped);
    ft_vr_hand_scroll("4 1 0 0.25 1");
    Frames(3);
    ft_vr_hand_scroll("4 1 end");
    const double released = down;
    Frames(10);
    assert(down > released && Event(pointer, vr::VREvent_ScrollSmooth));

    // The same device drives the mouse. Taking it back interrupts a fling.
    ray = false;
    assert(!Event(pointer, vr::VREvent_MouseMove));
    const double taken = down;
    ft_vr_hand_scroll("4 2 0 0.1 1");
    Frames(10);
    assert(down == taken && !Event(pointer, vr::VREvent_ScrollDiscrete));

    // A gesture starting on Steam's menu stays there, even if focus changes mid-pinch.
    ray = true;
    g_mouseScreen = -1;
    ft_vr_hand_scroll("4 3 0 0 1");
    g_mouseScreen = panel;
    ft_vr_hand_scroll("4 3 0 0.2 1");
    assert(!Event(pointer, vr::VREvent_ScrollDiscrete));
    ftvr::g_meta = true;
    ft_vr_hand_scroll("4 4 0 0.2 1");
    assert(!Event(pointer, vr::VREvent_ScrollDiscrete));
    ftvr::g_meta = false;
    ftvr::g_press.buttons = 1;
    ft_vr_hand_scroll("4 5 0 0.2 1");
    assert(!Event(pointer, vr::VREvent_ScrollDiscrete));
    ftvr::g_press.buttons = 0;

    // The hand controller still uses its own focus, even with the same gesture number.
    g_mouseScreen = -1;
    Event(hand, vr::VREvent_MouseMove);
    ft_vr_hand_scroll("5 5 0 0.1 -1");
    Frames(5);
    assert(down < taken && Event(hand, vr::VREvent_ScrollDiscrete));
    assert(!Event(pointer, vr::VREvent_ScrollDiscrete));
    std::puts("vrhandscroll-test: all passed");
}
