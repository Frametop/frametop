// Which Steam game has the gamepads (vrsteampad.cpp). Pure, tested by screens/tests/steampad-test.cpp.
//
// Steam Input owns every gamepad (a Bluetooth or USB one, the Frame controllers in SteamVR's own
// Gamepad mode) and gives it to one app: the one gamescope has focused. A game on a Frametop panel
// never is (gsforward.h: gamescope leaves a window forwarded to our overlay out of its focus), so its
// pad went to Steam's own UI instead. Nor is a game in SteamVR's theater or a Remote Play stream while
// a laser of ours has SteamVR's focus. So Frametop tells Steam which game it is
// (input/steampad.py: steam://forceinputappid), and no pad is copied or faked.
//
// The game: the app panel clicked or opened last, as long as it's there; else the game in SteamVR's
// theater; else what Remote Play streams. The Steam menu opening takes the pads, so it can be used with
// one, until it closes or a game's panel is clicked or opens. Not from a game whose panel rides on the
// dashboard (tiled there, say): opening the menu is how that game comes into view, so there it takes a
// click on Steam's own window.
#pragma once

#include <cstdint>
#include <vector>

namespace steampad {

// Say()'s app for whatever Remote Play streams: Steam knows which game that is.
constexpr uint32_t kStream = 0xffffffffu;

struct Panel {
    int index;
    uint32_t app;   // Steam's app id
    bool onMenu;    // shows with the dashboard
};

class Owner {
public:
    // A click on an app's panel.
    void Clicked(int index) { clicked_ = index; }
    // A click on a window of Steam's own.
    void SteamClicked() { steamClicked_ = true; }
    // Each tick: the Steam games' panels there are, the game in SteamVR's theater (0: none), Remote
    // Play running, the Steam menu open, and `blocked` (a VR game runs). The app with the pads, 0 Steam's own UI.
    uint32_t Tick(const std::vector<Panel> &panels, uint32_t theater, bool stream, bool menu, bool blocked) {
        const bool opened = menu && !menuWas_;
        bool picked = false;
        for (const Panel &p : panels)
            if (!Find(was_, p.index) || p.index == clicked_) owner_ = p.index, picked = true;
        clicked_ = -1;
        was_ = panels;
        const Panel *own = Find(was_, owner_);
        if (!own && !was_.empty()) own = &was_.back();
        owner_ = own ? own->index : -1;
        if (steamClicked_ || (opened && !(own && own->onMenu))) menuHas_ = true;
        if (!menu || picked) menuHas_ = false;
        menuWas_ = menu, steamClicked_ = false;
        if (blocked || menuHas_) return 0;
        return own ? own->app : theater ? theater : stream ? kStream : 0;
    }

private:
    static const Panel *Find(const std::vector<Panel> &in, int index) {
        for (const Panel &p : in)
            if (p.index == index) return &p;
        return nullptr;
    }
    std::vector<Panel> was_;
    int owner_ = -1, clicked_ = -1;
    bool menuWas_ = false, menuHas_ = false, steamClicked_ = false;
};

}  // namespace steampad
