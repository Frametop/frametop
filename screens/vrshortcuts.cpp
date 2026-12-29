// Keyboard Shortcuts in a panel's bar menu (panelmenu.h): whether what the panel shows gets the keyboard
// shortcuts while it's typed in, or Frametop does (conf/ft_shortcut_focus.py has the list and the why).
//   Not decided here: the menu asks as it opens, and a press asks for the other one. The input relay has a
// remote display's computer and an app panel, ft-floatd the window floating on a panel, or on a desktop
// screen the one with the keyboard. Both answer "shortcuts N on|off [NAME]", or "none": no such row. A press
// tells ft-floatd that NAME back: with an answer from before the menu opened again, it's another window's.
#include "vrpanel.h"

#include <cstdio>
#include <string>

namespace ftvr {

void AskShortcuts(int i, const char *verb) {
    const auto it = g_screens.find(i);
    if (it == g_screens.end()) return;
    Screen &s = it->second;
    // (as the menu opens, what it knew is of whatever was there before: no row until the answer)
    if (verb[0] == 'a') s.shortcuts = -1, s.shortcutsName.clear();
    if (s.gsapp || s.steamDash || s.glueTo >= 0) return;
    const std::string ask = "shortcuts " + std::to_string(i + 1) + " " + verb;
    if (!s.remote) return SendFloat(verb[0] == 'a' ? ask : ask + " " + s.shortcutsName);
    char which[FT_REMOTE_WHICH];
    if (ft_remote_which(i, which, sizeof which)) SendRelay(ask + " " + which);
    else s.shortcuts = -1;   // (a single window of a PC's, a room's panel, an app that leaves them to Frametop)
}

bool ShortcutsAre(int i, const char *state, const char *name) {
    const auto it = g_screens.find(i);
    if (it == g_screens.end()) return false;
    it->second.shortcuts = state[0] == 'n' ? -1 : state[1] == 'n';
    it->second.shortcutsName = name;
    return true;
}

}  // namespace ftvr
