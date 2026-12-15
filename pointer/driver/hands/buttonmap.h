// Which chord presses which Frame controller button: ~/.config/frametop/hand-buttons.conf, or the
// defaults below without it. Plain parsing with no OpenVR, so pointer/tests/handbuttons-test.cpp
// checks it offline; Frametop Settings writes the same file (input-settings/hand_buttons.py).
//
// One line per chord, "[left.|right.]chord = button", # starts a comment:
//   chord   fingers that touch the thumb joined with + (index, middle, ring, little; pinky is
//           little), or fist for a closed hand
//   button  trigger, grip, primary, secondary, menu, bumper, thumbstick, system, stick, none, or
//           one of a side's own (right: a b x y menu; left: dpad_up dpad_down dpad_left
//           dpad_right view). primary is the right's a and the left's dpad_down, secondary the
//           right's b and the left's dpad_left, menu the right's menu and the left's view: where
//           SteamVR puts Touch and Index controllers' A/X and B/Y on a Frame controller
//           (frame_controller_remapping.json). stick is the pinch-and-drag thumbstick: hold the
//           chord and move the hand; a quick tap of it clicks the stick.
// Without a side, a line is for both hands. A later line for a chord replaces an earlier one, and
// none unmaps it. Lines that don't parse are reported and skipped.
#pragma once

#include "chords.h"

#include <cctype>
#include <string>
#include <vector>

namespace fthand {

// A Frame controller's buttons (frame_controller_profile.json), and stick for the drag stick.
enum class Btn { None, Trigger, Grip, A, B, X, Y, DpadUp, DpadDown, DpadLeft, DpadRight, Menu, View, System, Bumper, Thumbstick, Stick };

// The Frame controller buttons a hand device has (Btn's, but None and Stick).
constexpr int kBtnCount = int(Btn::Stick);

struct BtnName {
    const char *name;
    Btn right, left;   // what it is on each hand (None: not on that hand)
};
constexpr BtnName kBtnNames[] = {
    {"none", Btn::None, Btn::None},
    {"trigger", Btn::Trigger, Btn::Trigger},
    {"grip", Btn::Grip, Btn::Grip},
    {"primary", Btn::A, Btn::DpadDown},
    {"secondary", Btn::B, Btn::DpadLeft},
    {"menu", Btn::Menu, Btn::View},
    {"bumper", Btn::Bumper, Btn::Bumper},
    {"thumbstick", Btn::Thumbstick, Btn::Thumbstick},
    {"system", Btn::System, Btn::System},
    {"stick", Btn::Stick, Btn::Stick},
    {"a", Btn::A, Btn::None},
    {"b", Btn::B, Btn::None},
    {"x", Btn::X, Btn::None},
    {"y", Btn::Y, Btn::None},
    {"view", Btn::None, Btn::View},
    {"dpad_up", Btn::None, Btn::DpadUp},
    {"dpad_down", Btn::None, Btn::DpadDown},
    {"dpad_left", Btn::None, Btn::DpadLeft},
    {"dpad_right", Btn::None, Btn::DpadRight},
};

// Daenon's map (2026-12-06).
constexpr const char *kDefaultMap =
    "index = trigger\n"
    "fist = grip\n"
    "middle = primary\n"
    "ring = secondary\n"
    "little = menu\n"
    "index+middle = stick\n"
    "middle+ring = bumper\n";

struct ButtonMap {
    struct Entry {
        int chord;
        Btn button;
    };
    std::vector<Entry> side[2];   // [0] left, [1] right; one entry per chord

    Btn For(bool right, int chord) const {
        for (const Entry &e : side[right])
            if (e.chord == chord) return e.button;
        return Btn::None;
    }
    std::vector<int> Chords(bool right) const {
        std::vector<int> out;
        for (const Entry &e : side[right])
            if (e.button != Btn::None) out.push_back(e.chord);
        return out;
    }
    int StickChord(bool right) const {
        for (const Entry &e : side[right])
            if (e.button == Btn::Stick) return e.chord;
        return 0;
    }
};

// Whether a chord's pinch is the mouse's right button outside a VR game with the view: let go, a right
// click; held and moved, a scroll. The middle pinch and middle + ring, while they press what they do by
// default: on a panel SteamVR's laser makes A its Home and the bumper a second left click, and the hands
// had no right click at all (user report, 2026-12-11). Mapped to anything else, they press that everywhere.
inline bool RightPinch(int chord, Btn b) {
    return (chord == kMiddle && (b == Btn::A || b == Btn::DpadDown)) || (chord == (kMiddle | kRing) && b == Btn::Bumper);
}

// For logs: "index+middle", "fist", "none".
inline std::string ChordName(int chord) {
    if (chord == kFist) return "fist";
    if (chord & kFist) return "fist+" + ChordName(chord & ~kFist);
    std::string out;
    const char *names[4] = {"index", "middle", "ring", "little"};
    for (int f = 0; f < 4; ++f)
        if (chord & (1 << f)) out += (out.empty() ? "" : "+") + std::string(names[f]);
    return out.empty() ? "none" : out;
}

// For logs: the button by the Frame controller's input name ("a", "dpad_down", "stick").
inline const char *ButtonLabel(Btn b) {
    static const char *const names[] = {"none", "trigger", "grip", "a", "b", "x", "y", "dpad_up", "dpad_down", "dpad_left",
                                        "dpad_right", "menu", "view", "system", "bumper", "thumbstick", "stick"};
    const int i = int(b);
    return i >= 0 && i < int(sizeof names / sizeof *names) ? names[i] : "?";
}

namespace mapparse {

inline std::string Trim(const std::string &s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    std::string out = s.substr(a, b - a);
    for (char &c : out) c = char(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

// "index+middle" -> kIndex | kMiddle; 0 if it doesn't parse.
inline int Chord(const std::string &s) {
    if (s == "fist") return kFist;
    int mask = 0;
    size_t at = 0;
    while (at <= s.size()) {
        const size_t plus = s.find('+', at);
        const std::string f = Trim(s.substr(at, plus == std::string::npos ? std::string::npos : plus - at));
        const int bit = f == "index" ? kIndex : f == "middle" ? kMiddle : f == "ring" ? kRing
                        : f == "little" || f == "pinky" ? kLittle : 0;
        if (!bit || (mask & bit)) return 0;
        mask |= bit;
        if (plus == std::string::npos) break;
        at = plus + 1;
    }
    return mask;
}

inline void Set(std::vector<ButtonMap::Entry> &v, int chord, Btn b) {
    for (auto &e : v)
        if (e.chord == chord) {
            e.button = b;
            return;
        }
    v.push_back({chord, b});
}

}  // namespace mapparse

// Parses `text` over the defaults (a file holds only what it changes) unless `fromDefaults` is
// false. Each line that doesn't parse adds a message to errors.
inline ButtonMap ParseButtonMap(const std::string &text, std::vector<std::string> *errors = nullptr,
                                bool fromDefaults = true) {
    ButtonMap map;
    if (fromDefaults) map = ParseButtonMap(kDefaultMap, nullptr, false);
    size_t at = 0;
    int lineNo = 0;
    while (at < text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(at, end - at);
        at = end + 1, ++lineNo;
        if (const size_t hash = line.find('#'); hash != std::string::npos) line.resize(hash);
        line = mapparse::Trim(line);
        if (line.empty()) continue;
        auto fail = [&](const char *why) {
            if (errors) errors->push_back("line " + std::to_string(lineNo) + ": " + why);
        };
        const size_t eq = line.find('=');
        if (eq == std::string::npos) {
            fail("no =");
            continue;
        }
        std::string lhs = mapparse::Trim(line.substr(0, eq));
        const std::string rhs = mapparse::Trim(line.substr(eq + 1));
        bool sides[2] = {true, true};
        if (lhs.rfind("left.", 0) == 0) sides[1] = false, lhs = lhs.substr(5);
        else if (lhs.rfind("right.", 0) == 0) sides[0] = false, lhs = lhs.substr(6);
        const int chord = mapparse::Chord(lhs);
        if (!chord) {
            fail("unknown chord");
            continue;
        }
        const BtnName *name = nullptr;
        for (const BtnName &n : kBtnNames)
            if (rhs == n.name) name = &n;
        if (!name) {
            fail("unknown button");
            continue;
        }
        if (chord == kFist && name->right == Btn::Stick) {
            fail("a fist can't be the stick");
            continue;
        }
        for (int s = 0; s < 2; ++s) {
            if (!sides[s]) continue;
            const Btn b = s ? name->right : name->left;
            const bool sideless = b == Btn::None && std::string(name->name) != "none";
            if (sideless && !(sides[0] && sides[1])) {
                fail(s ? "not a button on the right controller" : "not a button on the left controller");
                continue;
            }
            // (a side-only name on a line for both hands maps only the hand that has it)
            if (!sideless) mapparse::Set(map.side[s], chord, b);
        }
        // one stick per hand: a later stick chord takes it from an earlier one
        for (int s = 0; s < 2; ++s)
            if (sides[s] && name->right == Btn::Stick)
                for (auto &e : map.side[s])
                    if (e.button == Btn::Stick && e.chord != chord) e.button = Btn::None;
    }
    return map;
}

}  // namespace fthand
