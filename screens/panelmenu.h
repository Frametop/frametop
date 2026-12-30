// The grab bar's menu (user, 2026-11-18, Option C, "the bar is the menu": "a quick tap opens up the menu
// on the drag bar, and a hold and press acts as the current behavior"). A panel's controls are its bar
// and its resize corner; everything its round buttons did is a row here, so a pooled set of controls is
// two overlays, not ten (chromepool.h). Pure: no OpenVR (screens/tests/panelmenu-test.cpp).
// vrbarmenu.cpp draws the rows and does what they say; vr.cpp tells a tap on the bar from a hold.
#pragma once

#include "appscale.h"
#include "barside.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace panelmenu {

enum class Item {
    Curve,         // curved round the head, or flat (a tile, blue when on)
    Rotate,        // held: turn it like a knob; tapped: level it (a tile)
    Dock,          // a floating window back onto its desktop screen (a tile)
    Close,         // a floating window closed (a tile)
    Placement,     // the placement page (its value: where the panel lives)
    InRoom,        // placement: left in the room
    KeepInView,    // placement: pinned to the head (any panel but Steam's own window)
    OnDashboard,   // placement: pinned to the SteamVR dashboard on its own, a panel in the room that rides on it (any panel)
    Tiled,         // placement: on the dashboard's tiles (dashtiles.h)
    StayShown,     // ...and shown with the dashboard closed too (checked when on, while anchored)
    CentreDisplay, // the tiles' main (centre) display, straight ahead (checked when it is; a tile)
    MoveAll,       // held: carry every panel, in the room and on the dashboard, as they stand (not from one on the head or a wrist)
    Theater,       // View in Theater (Steam's tile, a Steam game's panel)
    BarPosition,   // the edges page (its value: the bar's edge)
    Reset,         // reset the layout (asks first)
    Back,          // a page back to the main one
    Edge,          // the bar on that edge (Row::side)
    Inside,        // the bar inside the panel's edge, over its content
    Outside,       // the bar past the panel's edge
    Scale,         // a PC app window's scale page (its value: the scale)
    ScaleStep,     // that scale (Row::percent)
    ResolutionLock, // edges and corners scale the same pixels
    LockSize,      // its size locked: no resize handle, corner or edge (checked when on; vrsizelock.cpp)
    CurveRadius,   // a curved display's radius: a slider, dragged or tapped along (not a click: it stays open)
    CurveAuto,     // ...automatic, its distance from the head each time it's moved (checked when it is)
    GameFloat,     // Float in World: it stays shown inside a game (checked when on; vrgamefloat.cpp)
    Shortcuts,     // Keyboard Shortcuts: what it shows gets them while it's typed in, not Frametop (checked when on; vrshortcuts.cpp)
};

struct Row {
    Item item;
    barside::Side side = barside::Side::Bottom;   // an Edge row's
    int percent = 100;                            // a ScaleStep row's
    bool operator==(const Row &o) const {
        return item == o.item && (item != Item::Edge || side == o.side) && (item != Item::ScaleStep || percent == o.percent);
    }
};

// What the panel is, for the rows it gets.
struct Kind {
    bool floating = false;   // a floating window
    bool gsapp = false;      // a gamescope app's panel
    bool theater = false;    // View in Theater offered
    bool anchored = false;   // on the dashboard now
    bool scales = false;     // a PC app window's panel whose PC takes a scale for it
    bool rides = false;      // pinned to the head or a wrist: it goes with that, not with the others
    bool tiled = false;      // a dashboard tile
    bool centres = false;    // a tile that can be the centre display (on the grid, not Steam's page)
    bool curved = false;     // curved now
    bool views = true;       // it can be kept in view (not Steam's own window: Steam paints it only with the dashboard)
    bool gameFloats = false; // it can stay shown in a game (GameFloatOffered)
    bool shortcuts = false;  // it shows an app or a computer that can have the keyboard shortcuts (Screen::shortcuts)
};

// Desktop screens and remote displays have the layout's own row (reset).
inline bool LayoutRows(const Kind &k) { return !k.floating && !k.gsapp; }

// The pages (user, 2026-11-19: the Option C design): Main's quick tiles on top, then its list (Placement,
// View in Theater, Move All Windows, Bar Position, Lock Size, Resolution Lock, Reset Layout); Placement's and the edges' choices;
// a PC app window's scales.
enum class Page { Main, Placement, Edges, Scale };

// Quick tiles: the toggles and actions flipped often, in a strip across the top of the main page.
inline bool Tile(Item i) { return i == Item::Curve || i == Item::Rotate || i == Item::Dock || i == Item::Close; }

inline std::vector<Row> Main(const Kind &k) {
    std::vector<Row> r;  // (reserved, then pushed: GCC 16's -O2 -Warray-bounds misreads growing an initializer list)
    r.reserve(16);
    r.push_back({Item::Curve}), r.push_back({Item::Rotate});
    if (k.floating) r.push_back({Item::Dock}), r.push_back({Item::Close});
    // (user, 2026-11-29: "if the user selectes curve on the display it should display the curve radius
    // as a slider on the menu and hide it when curve is not selected"; any panel's, an app window's too:
    // the first one hid it there, and Curved "closed the menu and re-opening it doesn't show the slider")
    if (k.curved) r.push_back({Item::CurveRadius}), r.push_back({Item::CurveAuto});
    r.push_back({Item::Placement});
    // (here, not on Placement's page: Tiled there closes the menu, so it took a second trip to find:
    // user, 2026-12-09, "our tiled windows don't have a main display, and so it's impossible to set one")
    if (k.anchored && k.centres) r.push_back({Item::CentreDisplay});
    // (user, 2026-12-21: "a new setting for float in world ... that specific window stays showing while they are inside of a game")
    if (k.gameFloats) r.push_back({Item::GameFloat});
    // (user, 2026-12-29: "when you are focused on a window, that window actually gets the keyboard shortcuts", for those switched on)
    if (k.shortcuts) r.push_back({Item::Shortcuts});
    if (k.scales) r.push_back({Item::Scale});
    if (k.theater) r.push_back({Item::Theater});
    if (!k.rides) r.push_back({Item::MoveAll});
    r.push_back({Item::BarPosition});
    // (user, 2026-11-29: "an option to disable the window resizing ui ... so they can't be accidentally resized")
    r.push_back({Item::LockSize});
    r.push_back({Item::ResolutionLock});
    if (LayoutRows(k)) r.push_back({Item::Reset});
    return r;
}

// Where the panel lives: in the room, in view (any but Steam's own window; user, 2026-12-26:
// a game too, to play in a car), on the dashboard (any panel, user
// 2026-11-27: "All displays should be able to do the on dashboard option. Even if they're just single
// apps"), tiled, and Stay Shown while it's tiled (the dashboard pin "completely separate from tiled mode").
inline std::vector<Row> Placement(const Kind &k) {
    std::vector<Row> r;
    r.reserve(7);
    r.push_back({Item::Back}), r.push_back({Item::InRoom});
    if (k.views) r.push_back({Item::KeepInView});
    r.push_back({Item::OnDashboard}), r.push_back({Item::Tiled});
    if (k.anchored) r.push_back({Item::StayShown});
    return r;
}

// The edges page. From the main page it starts with Back; from a right click on the bar (as before
// Option C) it's the edges alone, and View in Theater under them where the panel has it. Under the
// edges, inside that edge or past it (barside::Inset): this panel's own choice.
inline std::vector<Row> Edges(const Kind &k, bool back) {
    std::vector<Row> r;
    if (back) r.push_back({Item::Back});
    for (barside::Side s : barside::kAll) r.push_back({Item::Edge, s});
    r.push_back({Item::Outside}), r.push_back({Item::Inside});
    if (!back && k.theater) r.push_back({Item::Theater});
    return r;
}

// A PC app window's scales.
inline std::vector<Row> Scales() {
    std::vector<Row> r;
    r.push_back({Item::Back});
    for (int p : appscale::kPercents) r.push_back({Item::ScaleStep, barside::Side::Bottom, p});
    return r;
}

inline std::vector<Row> Rows(Page p, const Kind &k, bool back) {
    if (p == Page::Scale) return k.scales ? Scales() : Main(k);
    return p == Page::Placement ? Placement(k) : p == Page::Edges ? Edges(k, back) : Main(k);
}

inline std::string Label(const Row &r) {
    switch (r.item) {
        case Item::Curve: return "Curved";
        case Item::Rotate: return "Rotate";
        case Item::Dock: return "To Desktop";
        case Item::Close: return "Close";
        case Item::Placement: return "Placement";
        case Item::InRoom: return "In the Room";
        case Item::KeepInView: return "Keep in View";
        case Item::OnDashboard: return "On Dashboard";
        case Item::Tiled: return "Tiled";
        case Item::StayShown: return "Stay Shown";
        case Item::CentreDisplay: return "Main Display";
        case Item::MoveAll: return "Move All Windows";
        case Item::Theater: return "View in Theater";
        case Item::BarPosition: return "Bar Position";
        case Item::Reset: return "Reset Layout";
        case Item::Back: return "Back";
        case Item::Edge: return barside::Label(r.side);
        case Item::Inside: return "Inside the Edge";
        case Item::Outside: return "Outside the Edge";
        case Item::Scale: return "Scale";
        case Item::ScaleStep: return appscale::Label(r.percent);
        case Item::LockSize: return "Lock Size";
        case Item::ResolutionLock: return "Resolution Lock";
        case Item::CurveRadius: return "Curve Radius";
        case Item::CurveAuto: return "Automatic Radius";
        case Item::GameFloat: return "Float in World";
        case Item::Shortcuts: return "Keyboard Shortcuts";
    }
    return "";
}

// One of a page's choices: the one picked gets a check.
inline bool Choice(Item i) {
    return i == Item::InRoom || i == Item::KeepInView || i == Item::OnDashboard || i == Item::Tiled || i == Item::Edge || i == Item::Inside ||
           i == Item::Outside || i == Item::ScaleStep;
}
// On or off (Curved's tile blue, Stay Shown, Main Display and Lock Size checked; Main Display once
// on is turned off only by choosing another).
inline bool Toggle(Item i) {
    return i == Item::Curve || i == Item::StayShown || i == Item::CentreDisplay || i == Item::LockSize ||
           i == Item::ResolutionLock || i == Item::CurveAuto || i == Item::GameFloat || i == Item::Shortcuts;
}
// It opens a page (a chevron at its right).
inline bool Opens(Item i) { return i == Item::Placement || i == Item::BarPosition || i == Item::Scale; }

// Pressed and held, not clicked: these start on the press and end on the release, as their buttons did.
inline bool Held(Item i) { return i == Item::Rotate || i == Item::MoveAll; }

// A rule above it: the start of a group (the tiles' own rule is the layout's).
inline bool RuleAbove(const std::vector<Row> &rows, size_t at) {
    if (at == 0 || at >= rows.size()) return false;
    const Item i = rows[at].item, before = rows[at - 1].item;
    return i == Item::Reset || i == Item::StayShown || (i == Item::Theater && before == Item::Inside) ||
           (i == Item::Placement && before == Item::CurveAuto);   // (the radius's two rows are a group)
}

// ---------------------------------------------------------------- the curve radius slider

// A slider row (drawn taller, with a track: menulayout.h, barmenuart.h): a press on it sets its value at
// the point pressed and a drag follows; the menu stays open.
inline bool Slider(Item i) { return i == Item::CurveRadius; }
// These rows change what the menu shows and leave it open: the radius's rows, and Curved (they come or
// go under it).
inline bool StaysOpen(Item i) { return Slider(i) || i == Item::CurveAuto || i == Item::Curve; }

// The slider's ends, as Frametop Settings' Curve radius has them (0.3 to 10 m), on a log scale: the
// radii that matter up close (0.5 to 2 m) get most of the track.
constexpr double kRadiusMin = 0.3, kRadiusMax = 10;
// The radius at a share of the track (0 its left end, 1 its right), to the centimetre.
inline double RadiusAt(double share) {
    const double r = kRadiusMin * std::pow(kRadiusMax / kRadiusMin, std::clamp(share, 0.0, 1.0));
    return std::clamp(std::round(r * 100) / 100, kRadiusMin, kRadiusMax);
}
// Where a radius is on the track, 0..1 (one past an end sits at that end).
inline double RadiusShare(double metres) {
    if (!(metres > kRadiusMin)) return 0;
    return std::clamp(std::log(metres / kRadiusMin) / std::log(kRadiusMax / kRadiusMin), 0.0, 1.0);
}
inline std::string RadiusLabel(double metres) {
    char b[24];
    std::snprintf(b, sizeof b, "%.2f m", metres);
    return b;
}

// The grey capitals over a page's choices, or none.
inline const char *Caption(const std::vector<Row> &rows, size_t at) {
    if (at >= rows.size()) return nullptr;
    const Item i = rows[at].item, before = at > 0 ? rows[at - 1].item : Item::Back;
    if (i == Item::InRoom) return "Placement";
    if (i == Item::ScaleStep && before != Item::ScaleStep) return "Scale";
    if (i == Item::Edge && before != Item::Edge) return "Controls Position";
    if (i == Item::Outside) return "Outside or Inside";
    return nullptr;
}

// ---------------------------------------------------------------- a tap on the bar

// A press on the bar waits before it moves the panel (user, 2026-11-19: "It should wait a second to half
// a second before actually moving the display when you grab it", so a tap doesn't make it jump). Held
// still that long, the move starts (CarryNow); moved or turned past the limits sooner, it starts then,
// so a quick swing isn't left behind. Either way it starts from where the panel is then: nothing jumps.
// Let go before either, still, and it was a tap: the menu opens. The panel never moved.
// The device's own movement, not the panel's: a 1 degree wobble moves a panel 2 m out 3.5 cm.
struct TapLimits {
    int64_t ms = 500;          // the hold before the move starts (a soft trigger pull takes 300 to 400 ms)
    double metres = 0.02;      // the device moved under this
    double radians = 0.07;     // ...and turned under this (4 degrees)
};

inline bool Still(double movedM, double turnedRad, const TapLimits &l = {}) {
    return movedM < l.metres && turnedRad < l.radians;
}

// The press held this long, the device moved and turned this much: does the move start now?
inline bool CarryNow(int64_t heldMs, double movedM, double turnedRad, const TapLimits &l = {}) {
    return heldMs >= l.ms || !Still(movedM, turnedRad, l);
}

// Let go now: was it a tap (the move never started)?
inline bool IsTap(int64_t heldMs, double movedM, double turnedRad, const TapLimits &l = {}) {
    return heldMs >= 0 && !CarryNow(heldMs, movedM, turnedRad, l);
}

// A press waiting on the bar, each tick (vr.cpp's BarHold): it waits on, its move starts, or it's dropped.
// Dropped: the panel's already moving (`busy`), the laser has no pose, the panel isn't shown (hidden,
// paused). A press that would carry while its controller holds nothing (`holds` 0; 1 held, -1 unknown,
// SteamVR tells only in VR games) lost its release somewhere: no move with no button down.
enum class Wait { Keep, Carry, Drop };
inline Wait HoldStep(int64_t heldMs, double movedM, double turnedRad, bool busy, bool posed, bool shown, int holds,
                     const TapLimits &l = {}) {
    if (busy || !posed || !shown) return Wait::Drop;
    if (!CarryNow(heldMs, movedM, turnedRad, l)) return Wait::Keep;
    return holds == 0 ? Wait::Drop : Wait::Carry;
}

}  // namespace panelmenu
