// What the hand controllers and the pointer helper say to each other about buttons Frametop maps:
// one copy of both messages, for the ft_pointer driver (pointer/driver/hands) and the helper
// (pointer/helper/mappedbuttons.h, vrbuttons.h).
//
//   driver -> helper  "handbtn <left|right>/<button> 1|0 <us>" on @ft_pointer_helper as a chord's button
//                     goes down or up, and "... 2 <us>" every kRepeatS while it's still down: no press, so
//                     a helper that started meanwhile doesn't act on it. us: when it went down
//                     (CLOCK_MONOTONIC, microseconds), since whose a press is goes by when it began,
//                     however late it's read; a release's means nothing. One the helper's queue has no
//                     room for is said again until it's in, in order (none is, with no helper). A button
//                     neither said still down nor let go for kLetGoS lets go.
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

enum class Say { Up = 0, Down = 1, Still = 2 };

// A button's message into msg; its length. at: when it went down (s).
inline int Press(char *msg, size_t size, bool right, const char *button, Say say, double at) {
    return std::snprintf(msg, size, "%s%s/%s %d %lld", kPress, right ? "right" : "left", button, int(say), (long long)(at * 1e6));
}
// What follows kPress: the button's name, what's said of it, and since when (*at stays as it is if it
// doesn't say). False for anything else.
inline bool ReadPress(const char *args, char (&name)[64], Say *say, double *at) {
    int v = 0;
    long long us = 0;
    const int n = std::sscanf(args, " %63s %d %lld", name, &v, &us);
    if (n < 2 || v < 0 || v > 2) return false;
    *say = Say(v);
    if (n == 3) *at = double(us) / 1e6;
    return true;
}

// Whether the "taken" file's text, written age seconds ago (negative: there is none), takes a button.
inline bool Takes(const std::string &text, double age, bool right, const char *button) {
    if (age < 0 || age >= kLetGoS || text.rfind("taken ", 0) != 0) return false;
    const std::string name = std::string(right ? " right/" : " left/") + button + " ";
    return (text.substr(5, text.find('\n') - 5) + " ").find(name) != std::string::npos;
}

}  // namespace ftbuttons
