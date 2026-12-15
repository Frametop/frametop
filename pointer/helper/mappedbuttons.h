// Which Frame controller buttons Frametop maps now, and which of those are down (vrbuttons.h reads
// SteamVR for it). Header-only and free of OpenVR, so pointer/tests/mappedbuttons-test.cpp can drive it.
//
// A mapped button is down while a real controller presses it (SteamVR input) or one of Frametop's hand
// controllers does (pointer/driver/hands). The hand controllers say so themselves: the ft_pointer driver
// sends "handbtn <hand>/<button> 1|0" on @ft_pointer_helper as one goes down or up, and again every
// second while it's down (pointer/driver/hands/buttonlink.h); a press it hasn't said again for kHandHoldS
// lets go, as its release was lost. SteamVR delivers the helper nothing from the hand controllers while
// the headset is worn (2026-12-15: none of its action sets active while worn, all of them in standby, with
// global input from overlays on), so a chord's mapped button did nothing. A hand controller's press that
// SteamVR does deliver (it did for a second after the headset woke) doesn't count: the driver has said it
// already, and two presses of a toggle undo each other. Either way the rules are a real controller's:
// only mapped buttons ("vrbind"), only outside games unless "+games", and every button while the
// settings app captures one ("vrbind *").
#pragma once

#include <cstdio>
#include <cstring>
#include <string>

namespace mappedbuttons {

constexpr const char *kButtons[] = {
    "left/view",   "left/dpad_up", "left/dpad_down", "left/dpad_left", "left/dpad_right", "left/bumper",
    "left/trigger", "left/grip",   "left/thumbstick", "right/menu",    "right/a",         "right/b",
    "right/x",     "right/y",      "right/bumper",   "right/trigger",  "right/grip",      "right/thumbstick"};
constexpr int kCount = sizeof kButtons / sizeof kButtons[0];
constexpr double kHandHoldS = 3;   // a hand controller's press not said again for this long lets go (s)

// kButtons' index of a button's name, or -1.
inline int Find(const char *name) {
    for (int i = 0; i < kCount; ++i)
        if (std::strcmp(name, kButtons[i]) == 0) return i;
    return -1;
}

// What SteamVR input says of a button: up (or not read), down on a real controller, or down on one of
// Frametop's hand controllers, which doesn't count (above).
enum class Steam { Up, Down, HandDown };

class Buttons {
  public:
    // "vrbind" arguments: [+games] then button names, "*" (all) or "-" (none). Returns what's
    // bound now.
    std::string Bind(const char *args) {
        bool want[kCount] = {};
        char word[64];
        int used = 0;
        games_ = capture_ = false;
        while (std::sscanf(args, " %63s%n", word, &used) == 1) {
            args += used;
            if (std::strcmp(word, "+games") == 0) games_ = true;
            if (std::strcmp(word, "*") == 0) capture_ = true;
            for (int i = 0; i < kCount; ++i)
                if (std::strcmp(word, "*") == 0 || std::strcmp(word, kButtons[i]) == 0) want[i] = true;
        }
        for (int i = 0; i < kCount; ++i) bound_[i] = want[i];
        return Bound();
    }

    std::string Bound() const {
        std::string s;
        for (int i = 0; i < kCount; ++i)
            if (bound_[i]) s += (s.empty() ? "" : " ") + std::string(kButtons[i]);
        return (s.empty() ? "-" : s) + (games_ ? " (in games too)" : " (outside games)");
    }

    bool IsBound(int i) const { return bound_[i]; }
    bool Games() const { return games_; }
    // The mapped buttons are Frametop's now: outside games, in them too with "+games", and every one
    // while capturing. inGame: a scene application is running.
    bool Take(bool inGame) const { return !inGame || games_ || capture_; }
    // A hand controller holds button i (its last "handbtn" said so).
    bool HandDown(int i) const { return hand_[i]; }

    // "handbtn" arguments at now (s): "<hand>/<button> 1|0", a hand controller's button down or up.
    // False for one that doesn't parse or isn't a button here.
    bool Hand(const char *args, double now) {
        char name[64];
        int v = 0;
        if (std::sscanf(args, " %63s %d", name, &v) != 2) return false;
        const int i = Find(name);
        if (i < 0) return false;
        hand_[i] = v != 0, handAt_[i] = now;
        return true;
    }

    // Every frame, at now (s): steam[i] is what SteamVR says of button i. send(button, pressed) for
    // each change; a button that's unbound (or no longer Frametop's) while down is released, so no
    // action stays held.
    template <class Send> void Update(const Steam *steam, bool inGame, double now, Send send) {
        const bool take = Take(inGame);
        for (int i = 0; i < kCount; ++i) {
            if (hand_[i] && now - handAt_[i] >= kHandHoldS) hand_[i] = false;
            const bool down = bound_[i] && take && (steam[i] == Steam::Down || hand_[i]);
            if (down != down_[i]) {
                down_[i] = down;
                send(kButtons[i], down);
            }
        }
    }

  private:
    bool bound_[kCount] = {}, down_[kCount] = {}, hand_[kCount] = {};
    double handAt_[kCount] = {};   // when the hand controllers last said hand_
    bool games_ = false, capture_ = false;
};

}  // namespace mappedbuttons
