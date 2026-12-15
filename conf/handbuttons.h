// What the hand controllers and the pointer helper say to each other about buttons Frametop maps:
// one copy of both messages, for the ft_pointer driver (pointer/driver/hands) and the helper
// (pointer/helper/mappedbuttons.h, vrbuttons.h).
//
//   driver -> helper  "handbtn <left|right>/<button> 1|0" on @ft_pointer_helper as a chord's button goes
//                     down or up, and again every kRepeatS while it's down. One not said again for
//                     kLetGoS lets go: its release was lost.
//   helper -> driver  $XDG_RUNTIME_DIR/frametop-hands/taken, "taken <hand>/<button> ...": the buttons
//                     whose presses are Frametop's alone now (HANDS_MAPPED, HANDS_MAPPED_GAMES), which the
//                     driver keeps from SteamVR. Written on a change, and every kRepeatS while any is
//                     taken; one older than kLetGoS is left over from a helper that stopped, and takes
//                     nothing.
//
// Buttons by the Frame's input profile's names ("right/b", "left/dpad_up").
// Header only and free of OpenVR, so the tests can use it.
#pragma once

#include <cstddef>
#include <cstdio>
#include <string>

namespace ftbuttons {

constexpr double kRepeatS = 1, kLetGoS = 3;
constexpr const char *kPress = "handbtn ";

// A press's or release's message into msg; its length.
inline int Press(char *msg, size_t size, bool right, const char *button, bool down) {
    return std::snprintf(msg, size, "%s%s/%s %d", kPress, right ? "right" : "left", button, down ? 1 : 0);
}
// What follows kPress: the button's name and whether it's down. False for anything else.
inline bool ReadPress(const char *args, char (&name)[64], bool *down) {
    int v = 0;
    if (std::sscanf(args, " %63s %d", name, &v) != 2) return false;
    *down = v != 0;
    return true;
}

// Whether the "taken" file's text, written age seconds ago (negative: there is none), takes a button.
inline bool Takes(const std::string &text, double age, bool right, const char *button) {
    if (age < 0 || age >= kLetGoS || text.rfind("taken ", 0) != 0) return false;
    const std::string name = std::string(right ? " right/" : " left/") + button + " ";
    return (text.substr(5, text.find('\n') - 5) + " ").find(name) != std::string::npos;
}

}  // namespace ftbuttons
