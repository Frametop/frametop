// Which Frame controller buttons Frametop maps now, and which of those are down (vrbuttons.h reads
// SteamVR for it). Header-only and free of OpenVR, so pointer/tests/mappedbuttons-test.cpp can drive it.
//
// A mapped button is down while a real controller presses it (SteamVR input) or one of Frametop's hand
// controllers does (pointer/driver/hands). The hand controllers say so themselves ("handbtn",
// conf/handbuttons.h): SteamVR delivers the helper nothing from them while the headset is worn
// (2026-12-15: none of its action sets active while worn, all of them in standby, with global input from
// overlays on), so a chord's mapped button did nothing. A hand controller's press that SteamVR does
// deliver (it did for a second after the headset woke) doesn't count: the driver has said it already, and
// two presses of a toggle undo each other. Each "handbtn" is acted on in turn, so a tap whose press and
// release are read together is still both. A hand's press counts only if the button was Frametop's as it
// began (which it says, so one read late counts the same), and until it isn't: a fist held on as a game
// ends is the game's.
//
// A real controller's mapped button is Frametop's alone, and only outside games unless "+games". A hand's
// is its wearer's choice (user, 2026-12-15: "both, but have it toggleable for in games, and also toggle it
// for frametop only"): SteamVR gets the press too, or it's Frametop's alone ("+hands-only"), and in a game
// it's left to the game unless "+hands-games" (SteamVR gets it too) or "+hands-games-only". Taken() is
// what the driver then keeps from SteamVR. While the settings app captures a button ("vrbind *") every
// button counts, from both, and the driver keeps nothing.
#pragma once

#include "../../conf/handbuttons.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace mappedbuttons {

constexpr const char *kButtons[] = {
    "left/view",   "left/dpad_up", "left/dpad_down", "left/dpad_left", "left/dpad_right", "left/bumper",
    "left/trigger", "left/grip",   "left/thumbstick", "right/menu",    "right/a",         "right/b",
    "right/x",     "right/y",      "right/bumper",   "right/trigger",  "right/grip",      "right/thumbstick"};
constexpr int kCount = sizeof kButtons / sizeof kButtons[0];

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
    // "vrbind" arguments: the words above, then button names, "*" (all) or "-" (none); a name with
    // "@hands" or "@controllers" after it is bound for those alone. Returns what's bound now.
    std::string Bind(const char *args) {
        for (int i = 0; i < kCount; ++i) real_.bound[i] = hands_.bound[i] = false;
        real_.games = hands_.games = capture_ = only_ = gamesOnly_ = false;
        char word[64];
        int used = 0;
        while (std::sscanf(args, " %63s%n", word, &used) == 1) {
            args += used;
            if (!std::strcmp(word, "+games")) real_.games = true;
            else if (!std::strcmp(word, "+hands-only")) only_ = true;
            else if (!std::strcmp(word, "+hands-games")) hands_.games = true;
            else if (!std::strcmp(word, "+hands-games-only")) hands_.games = gamesOnly_ = true;
            else BindName(word);
        }
        return Bound();
    }

    std::string Bound() const {
        std::string s;
        for (int i = 0; i < kCount; ++i)
            if (IsBound(i))
                s += (s.empty() ? "" : " ") + std::string(kButtons[i]) +
                     (!hands_.bound[i] ? "@controllers" : !real_.bound[i] ? "@hands" : "");
        return (s.empty() ? "-" : s) + (real_.games ? " (in games too)" : " (outside games)") + "; hands: " +
               (only_ ? "Frametop only" : "SteamVR too") + ", in games " +
               (!hands_.games ? "the game's" : gamesOnly_ ? "Frametop only" : "the game too");
    }

    bool IsBound(int i) const { return real_.bound[i] || hands_.bound[i]; }
    bool Games() const { return real_.games; }
    // Whether SteamVR should read button i for a real controller now. inGame: a scene application that
    // needs the controllers runs.
    bool Reads(int i, bool inGame) const { return real_.bound[i] && (!inGame || real_.games || capture_); }
    // A hand controller holds button i (its last "handbtn" said so).
    bool HandDown(int i) const { return hand_[i]; }
    // A hand controller holds any button: a chord of the hand's, though ft-hands may not see a pinch in it.
    bool HandHolds(bool right) const {
        for (int i = 0; i < kCount; ++i)
            if (hand_[i] && (std::strncmp(kButtons[i], "right/", 6) == 0) == right) return true;
        return false;
    }

    // "handbtn" arguments at now (s): a hand controller's button down or up, for the next Update. False
    // for one that doesn't parse or isn't a button here.
    bool Hand(const char *args, double now) {
        char name[64];
        ftbuttons::Say say;
        double since = now;
        if (!ftbuttons::ReadPress(args, name, &say, &since)) return false;
        const int i = Find(name);
        if (i < 0) return false;
        said_.push_back({i, say, since, now});
        return true;
    }

    // Every frame, at now (s): steam[i] is what SteamVR says of button i. send(button, pressed) for
    // each change; a button that's unbound (or no longer Frametop's) while down is released, so no
    // action stays held.
    template <class Send> void Update(const Steam *steam, bool inGame, double now, Send send) {
        auto settle = [&](int i) {
            mine_[i] = mine_[i] && hand_[i] && TakesHand(i, inGame);
            const bool down = (Reads(i, inGame) && steam[i] == Steam::Down) || mine_[i];
            if (down != down_[i]) send(kButtons[i], down_[i] = down);
        };
        // (the game ended some time since the last Update, so a press before this one may be the game's)
        for (int i = 0; i < kCount; ++i)
            if (!TakesHand(i, inGame) || !TakesHand(i, wasInGame_)) notOursAt_[i] = now;
        wasInGame_ = inGame;
        for (const Said &e : said_) {
            if (e.say == ftbuttons::Say::Still && !hand_[e.button]) continue;   // (pressed before this helper ran)
            const bool down = e.say != ftbuttons::Say::Up;
            if (e.say == ftbuttons::Say::Down) mine_[e.button] = e.since > notOursAt_[e.button];
            hand_[e.button] = down, handAt_[e.button] = e.at;
            settle(e.button);
        }
        said_.clear();
        for (int i = 0; i < kCount; ++i) {
            if (hand_[i] && now - handAt_[i] >= ftbuttons::kLetGoS) hand_[i] = false;
            settle(i);
        }
    }

    // The "taken" file's line (conf/handbuttons.h): the hands' buttons that are Frametop's alone now.
    std::string Taken(bool inGame) const {
        std::string s = "taken";
        if (!capture_ && (inGame ? gamesOnly_ : only_))
            for (int i = 0; i < kCount; ++i)
                if (hands_.bound[i]) s += std::string(" ") + kButtons[i];
        return s;
    }

  private:
    // What "vrbind" says for the real controllers, or for the hands.
    struct Source {
        bool bound[kCount] = {};
        bool games = false;   // in games too
    };
    struct Said {
        int button;
        ftbuttons::Say say;
        double since, at;   // when it went down or up, and when that was read
    };

    void BindName(char *word) {
        bool real = true, hands = true;
        if (char *at = std::strchr(word, '@')) {
            hands = !std::strcmp(at, "@hands"), real = !std::strcmp(at, "@controllers");
            *at = 0;
        }
        const bool all = !std::strcmp(word, "*");
        if (all) capture_ = true;
        for (int i = 0; i < kCount; ++i)
            if (all || !std::strcmp(word, kButtons[i])) real_.bound[i] |= real, hands_.bound[i] |= hands;
    }
    bool TakesHand(int i, bool inGame) const { return hands_.bound[i] && (!inGame || hands_.games || capture_); }

    Source real_, hands_;
    bool capture_ = false, only_ = false, gamesOnly_ = false;   // only_: the hands' are Frametop's alone outside games
    bool down_[kCount] = {}, hand_[kCount] = {};
    bool mine_[kCount] = {};       // hand_'s press was Frametop's as it began, and since
    bool wasInGame_ = false;          // at the last Update
    double notOursAt_[kCount] = {};   // the last time a hand's press of it was not Frametop's
    double handAt_[kCount] = {};   // when the hand controllers last said hand_
    std::vector<Said> said_;       // the "handbtn"s since the last Update
};

}  // namespace mappedbuttons
