// Unit tests for the Frame controller buttons Frametop maps (pointer/helper/mappedbuttons.h): which are
// down, from a real controller (SteamVR input) or a hand controller ("handbtn"), and the hand controllers'
// side of it (pointer/driver/hands/buttonlink.h): what the ft_pointer driver sends as a chord presses and
// lets go of a button.
// Build and run: just test-c (or g++ -std=c++17 -I. pointer/tests/mappedbuttons-test.cpp).
#include "pointer/driver/hands/buttonlink.h"
#include "pointer/helper/mappedbuttons.h"

#include <cstdio>
#include <string>
#include <vector>

using mappedbuttons::Steam;

static int failures = 0;
#define CHECK(cond, ...)                                       \
    do {                                                       \
        if (!(cond)) {                                         \
            std::printf("FAIL %s:%d: ", __FILE__, __LINE__);   \
            std::printf(__VA_ARGS__);                          \
            std::printf("\n");                                 \
            ++failures;                                        \
        }                                                      \
    } while (0)

namespace {

// The helper's buttons, and what it sends the relay ("vrbtn right/b 1" as "right/b 1").
struct Helper {
    mappedbuttons::Buttons buttons;
    Steam steam[mappedbuttons::kCount] = {};
    std::vector<std::string> sent;

    // One frame of the main loop; what it sent.
    std::vector<std::string> Frame(double now, bool inGame = false) {
        sent.clear();
        buttons.Update(steam, inGame, now, [&](const char *b, bool down) { sent.push_back(std::string(b) + (down ? " 1" : " 0")); });
        return sent;
    }
    Steam &Of(const char *name) { return steam[mappedbuttons::Find(name)]; }
};

using Sent = std::vector<std::string>;

void HandPresses() {
    Helper h;
    CHECK(h.buttons.Bind(" right/b left/dpad_left") == "left/dpad_left right/b (outside games); hands: SteamVR too, in games the game's", "vrbind");
    CHECK(h.Frame(1).empty(), "nothing down");
    CHECK(h.buttons.Hand(" right/b 1", 1.0), "a hand's press parses");
    CHECK(h.Frame(1.0) == Sent{"right/b 1"}, "a hand's press of a mapped button goes to the relay");
    CHECK(h.buttons.Hand("right/b 2", 1.5) && h.Frame(1.5).empty(), "still down: no second press");
    CHECK(h.buttons.Hand("right/b 1", 1.55) && h.Frame(1.55).empty(), "...nor when its press is said twice");
    CHECK(h.buttons.Hand("right/b 0", 1.6) && h.Frame(1.6) == Sent{"right/b 0"}, "its release");
    CHECK(h.buttons.Hand("left/dpad_left 1", 2) && h.Frame(2) == Sent{"left/dpad_left 1"}, "the left hand's");
    CHECK(h.buttons.Hand("left/dpad_left 0", 2.1) && h.Frame(2.1) == Sent{"left/dpad_left 0"}, "...and its release");

    // Only mapped buttons, and only names it has.
    CHECK(h.buttons.Hand("right/y 1", 3) && h.Frame(3).empty(), "an unmapped button: nothing");
    CHECK(h.buttons.Hand("right/y 0", 3.1) && h.Frame(3.1).empty(), "...nor its release");
    CHECK(!h.buttons.Hand("left/b 1", 3) && !h.buttons.Hand("right/system 1", 3) && !h.buttons.Hand("right/b", 3) &&
              !h.buttons.Hand("right/b 3", 3) && !h.buttons.Hand("right/b x 5", 3) && !h.buttons.Hand("", 3),
          "a button the helper doesn't read, or no state: not taken");
    CHECK(h.Frame(3.2).empty(), "...and nothing pressed");

    // A press the hand doesn't say again lets go (its release was lost); one said again stays.
    h.buttons.Hand("right/b 1", 10);
    CHECK(h.Frame(10) == Sent{"right/b 1"}, "pressed");
    CHECK(h.Frame(12.5).empty(), "held within kLetGoS");
    h.buttons.Hand("right/b 2", 12.5);
    CHECK(h.Frame(15.25).empty(), "said again: held on");
    CHECK(h.Frame(15.5) == Sent{"right/b 0"}, "not said again for kLetGoS: let go");
    h.buttons.Hand("right/b 2", 15.6);
    CHECK(h.Frame(15.6).empty(), "...and still held then: no new press");

    // A helper that starts while the hand holds it: the press was the last one's.
    Helper restarted;
    restarted.buttons.Bind("right/b");
    restarted.buttons.Hand("right/b 2", 16);
    CHECK(restarted.Frame(16).empty(), "still down from before it ran: no press");
    restarted.buttons.Hand("right/b 0", 16.5);
    CHECK(restarted.Frame(16.5).empty(), "...nor a release");
    restarted.buttons.Hand("right/b 1", 17);
    CHECK(restarted.Frame(17) == Sent{"right/b 1"}, "...the next press is one");

    // Unmapped while down: let go; mapped again, it takes a new press.
    h.buttons.Hand("right/b 1", 20);
    CHECK(h.Frame(20) == Sent{"right/b 1"}, "pressed");
    h.buttons.Bind("left/dpad_left");
    CHECK(h.Frame(20.1) == Sent{"right/b 0"}, "unmapped while down: released");
    h.buttons.Bind("right/b");
    CHECK(h.Frame(20.2).empty(), "mapped again, still held: not a press");
    h.buttons.Hand("right/b 0", 20.21), h.buttons.Hand("right/b 1", 20.22);
    CHECK(h.Frame(20.25) == Sent{"right/b 1"}, "...pressed again: down");
    h.buttons.Bind("-");
    CHECK(h.Frame(20.3) == Sent{"right/b 0"}, "vrbind -: released");
}

void Games() {
    Helper h;
    h.buttons.Bind("right/b");
    h.buttons.Hand("right/b 1", 1);
    CHECK(h.Frame(1, true).empty(), "in a game the mapped buttons are the game's");
    CHECK(h.Frame(1.1, false).empty(), "the game gone, a button held since is still the game's");
    h.buttons.Hand("right/b 1 1150000", 1.16);
    CHECK(h.Frame(1.17, false) == Sent{"right/b 1"}, "...pressed again, it's Frametop's, its release heard or not");
    CHECK(h.Frame(1.2, true) == Sent{"right/b 0"}, "a game starting while it's held lets it go");
    CHECK(h.Frame(1.25, false).empty(), "...for good");
    h.buttons.Hand("right/b 0", 1.3);
    CHECK(h.Frame(1.3, true).empty(), "...once");

    // +games is the real controllers'; the hands have their own words.
    h.buttons.Bind("+games right/b");
    h.buttons.Hand("right/b 1", 2);
    CHECK(h.Frame(2, true).empty(), "+games: not the hands'");
    h.Of("right/b") = Steam::Down;
    CHECK(h.Frame(2.05, true) == Sent{"right/b 1"}, "...a real controller's, in a game too");
    h.Of("right/b") = Steam::Up;
    h.buttons.Hand("right/b 0", 2.1);
    CHECK(h.Frame(2.1, true) == Sent{"right/b 0"}, "...and its release");
    for (const char *words : {"+hands-games right/b", "+hands-games-only right/b"}) {
        h.buttons.Bind(words);
        h.buttons.Hand("right/b 1", 3);
        CHECK(h.Frame(3, true) == Sent{"right/b 1"}, "%s: a hand's, in a game", words);
        h.buttons.Hand("right/b 0", 3.1);
        CHECK(h.Frame(3.1, true) == Sent{"right/b 0"}, "...and its release");
        h.Of("right/b") = Steam::Down;
        CHECK(h.Frame(3.2, true).empty(), "...and not a real controller's");
        h.Of("right/b") = Steam::Up;
        h.Frame(3.3, true);
    }
}

// A tap whose press and release are read together is still both, in order.
void QuickTaps() {
    Helper h;
    h.buttons.Bind("right/b");
    h.buttons.Hand("right/b 1", 1), h.buttons.Hand("right/b 0", 1.01);
    CHECK(h.Frame(1.02) == (Sent{"right/b 1", "right/b 0"}), "a tap in one go");
    h.buttons.Hand("right/b 1", 2);
    h.Frame(2);
    h.buttons.Hand("right/b 0", 2.1), h.buttons.Hand("right/b 1", 2.11);
    CHECK(h.Frame(2.12) == (Sent{"right/b 0", "right/b 1"}), "let go and pressed again in one go");
    h.buttons.Hand("right/b 0", 2.2);
    h.Frame(2.2);
    h.buttons.Hand("right/b 1", 3), h.buttons.Hand("right/b 0", 3.01);
    CHECK(h.Frame(3.02, true).empty(), "a tap in a game that keeps its buttons: nothing");
}

// Bound for the real controllers or the hands alone (dictation, in games for one of them only).
void OneSource() {
    Helper h;
    h.buttons.Bind("right/a@hands right/b@controllers");
    h.Of("right/a") = h.Of("right/b") = Steam::Down;
    CHECK(h.Frame(1) == Sent{"right/b 1"}, "a real controller: only the one bound for it");
    h.Of("right/a") = h.Of("right/b") = Steam::Up;
    h.buttons.Hand("right/a 1", 2), h.buttons.Hand("right/b 1", 2);
    CHECK(h.Frame(2) == (Sent{"right/a 1", "right/b 0"}), "a hand: only its own");
    CHECK(!h.buttons.Reads(mappedbuttons::Find("right/a"), false) && h.buttons.Reads(mappedbuttons::Find("right/b"), false),
          "SteamVR is asked for the real controllers' only");
}

// What the driver keeps from SteamVR: the helper's line, read by the driver.
void Taken() {
    using fthand::Btn;
    mappedbuttons::Buttons b;
    b.Bind("right/b left/dpad_up");
    CHECK(b.Taken(false) == "taken" && b.Taken(true) == "taken", "by default SteamVR gets them too");
    b.Bind("+hands-only right/b left/dpad_up right/a@controllers");
    CHECK(b.Taken(false) == "taken left/dpad_up right/b" && b.Taken(true) == "taken", "Frametop only, outside games: %s",
          b.Taken(false).c_str());
    const std::string line = b.Taken(false);
    fthand::ButtonLink link;
    link.Taken(line, 0.5);
    CHECK(!link.ForSteamVR(true, Btn::B) && !link.ForSteamVR(false, Btn::DpadUp), "the driver keeps those");
    CHECK(link.ForSteamVR(false, Btn::B) && link.ForSteamVR(true, Btn::A) && link.ForSteamVR(true, Btn::Trigger), "...and no others");
    // A press is whose it was as it began, until it's let go.
    bool pressed[fthand::kBtnCount] = {};
    CHECK(!link.Begins(true, true, pressed), "nothing pressed: no need of a newer file");
    auto say = [&](double now) { link.Changes(true, true, pressed, now, [](const char *, int) { return true; }); };
    pressed[int(Btn::B)] = pressed[int(Btn::A)] = true;
    CHECK(link.Begins(true, true, pressed) && !link.Begins(true, false, pressed), "a press begins: the file is read for it");
    say(1);
    CHECK(!link.Begins(true, true, pressed), "...once");
    link.Taken("taken right/a", 0.5);
    CHECK(!link.ForSteamVR(true, Btn::B) && link.ForSteamVR(true, Btn::A), "held as what's taken changes: as they began");
    pressed[int(Btn::B)] = pressed[int(Btn::A)] = false, say(1.1);
    CHECK(link.ForSteamVR(true, Btn::B) && !link.ForSteamVR(true, Btn::A), "...the next presses: as it is now");
    link.Taken(line, 0.5);
    link.Taken(line, 3);
    CHECK(link.ForSteamVR(true, Btn::B), "an old file is a helper's that stopped");
    link.Taken("", -1);
    CHECK(link.ForSteamVR(true, Btn::B), "no file: nothing kept");
    b.Bind("+hands-games right/b");
    CHECK(b.Taken(true) == "taken", "both, in games");
    b.Bind("+hands-games-only right/b");
    CHECK(b.Taken(true) == "taken right/b" && b.Taken(false) == "taken", "Frametop only, in games");
    b.Bind("+hands-only *");
    CHECK(b.Taken(false) == "taken", "capturing: SteamVR keeps working");
}

void Capture() {
    Helper h;
    h.buttons.Bind("*");
    h.buttons.Hand("right/y 1", 1);
    CHECK(h.Frame(1, true) == Sent{"right/y 1"}, "capturing (vrbind *): any button, in a game too");
    h.buttons.Hand("right/y 0", 1.1);
    CHECK(h.Frame(1.1, true) == Sent{"right/y 0"}, "...and its release");
    h.buttons.Bind("right/b");
    h.buttons.Hand("right/y 1", 2);
    CHECK(h.Frame(2).empty(), "capture over: an unmapped button is nothing again");
}

// What a hand holds, for the laser's height limit: any of its own buttons, mapped or not.
void HandHolding() {
    Helper h;
    CHECK(!h.buttons.HandHolds(true) && !h.buttons.HandHolds(false), "nothing held");
    h.buttons.Hand("right/y 1", 1);
    h.Frame(1);
    CHECK(h.buttons.HandHolds(true) && !h.buttons.HandHolds(false), "an unmapped button of the right hand's: that hand only");
    h.buttons.Hand("left/dpad_left 1", 1.1), h.buttons.Hand("right/y 0", 1.1);
    h.Frame(1.1);
    CHECK(!h.buttons.HandHolds(true) && h.buttons.HandHolds(false), "let go, and the left hand's down");
    h.Frame(9);
    CHECK(!h.buttons.HandHolds(false), "not said again: its release was lost, so not held for good");
}

void SteamVROrigins() {
    Helper h;
    h.buttons.Bind("right/b right/a");
    // SteamVR delivers a hand controller's press too, sometimes (a second after the headset woke).
    h.Of("right/b") = Steam::HandDown;
    CHECK(h.Frame(1).empty(), "a hand controller's press from SteamVR doesn't count");
    h.buttons.Hand("right/b 1", 1.1);
    CHECK(h.Frame(1.1) == Sent{"right/b 1"}, "the driver's says it, once");
    h.buttons.Hand("right/b 0", 1.2);
    CHECK(h.Frame(1.2) == Sent{"right/b 0"}, "and its release lets go, whatever SteamVR still says");
    h.Of("right/b") = Steam::Up;
    CHECK(h.Frame(1.3).empty(), "SteamVR's release: nothing more");

    // A real controller's press counts, as before.
    h.Of("right/a") = Steam::Down;
    CHECK(h.Frame(2) == Sent{"right/a 1"}, "a real controller's press");
    h.Of("right/a") = Steam::Up;
    CHECK(h.Frame(2.1) == Sent{"right/a 0"}, "...and its release");

    // Down while either holds it: one press, one release.
    h.Of("right/a") = Steam::Down;
    h.buttons.Hand("right/a 1", 3);
    CHECK(h.Frame(3) == Sent{"right/a 1"}, "a controller and a hand: one press");
    h.Of("right/a") = Steam::Up;
    CHECK(h.Frame(3.1).empty(), "the controller let go, the hand holds on");
    h.buttons.Hand("right/a 0", 3.2);
    CHECK(h.Frame(3.2) == Sent{"right/a 0"}, "both up: released");
}

// The driver's messages for a hand's buttons, without "handbtn ".
struct Driver {
    fthand::ButtonLink link;
    bool pressed[fthand::kBtnCount] = {};
    std::vector<std::string> said, whole;   // "right/b 1", and with the time after it, as it's sent
    bool full = false;   // the helper's queue has no room

    Sent Frame(bool right, bool connected, double now) {
        said.clear(), whole.clear();
        link.Changes(right, connected, pressed, now, [&](const char *msg, int n) {
            if (full) return false;
            const std::string m(msg, size_t(n));
            whole.push_back(m.rfind("handbtn ", 0) == 0 ? m.substr(8) : "(not handbtn) " + m);
            said.push_back(whole.back().substr(0, whole.back().rfind(' ')));
            return true;
        });
        return said;
    }
};

void DriverMessages() {
    using fthand::Btn;
    Driver d;
    CHECK(d.Frame(true, true, 100).empty(), "nothing pressed: nothing said");
    d.pressed[int(Btn::B)] = true;
    CHECK(d.Frame(true, true, 100.01) == Sent{"right/b 1"}, "a chord presses b");
    CHECK(d.Frame(true, true, 100.5).empty(), "held: not every frame");
    CHECK(d.Frame(true, true, 101.0) == Sent{"right/b 2"}, "...but still down every kRepeatS");
    CHECK(d.whole == Sent{"right/b 2 100010000"}, "...since when: %s", d.whole.empty() ? "" : d.whole[0].c_str());
    CHECK(d.Frame(true, true, 101.5).empty(), "...and not between");
    d.pressed[int(Btn::B)] = false;
    CHECK(d.Frame(true, true, 101.6) == Sent{"right/b 0"}, "let go");
    CHECK(d.Frame(true, true, 103.2).empty(), "...said once");
    d.pressed[int(Btn::System)] = true;
    CHECK(!d.link.Begins(true, true, d.pressed) && d.Frame(true, true, 103.3).empty(), "the system button is SteamVR's: not sent");
    d.pressed[int(Btn::System)] = false;
    d.pressed[int(Btn::Menu)] = d.pressed[int(Btn::Thumbstick)] = true;
    CHECK(d.Frame(true, true, 103.4) == (Sent{"right/menu 1", "right/thumbstick 1"}), "two at once");
    CHECK(d.Frame(true, false, 103.5) == (Sent{"right/menu 0", "right/thumbstick 0"}),
          "the controller gone (a real one picked up): all let go, whatever the chords say");
    CHECK(d.Frame(true, false, 104.5).empty(), "...and nothing while it's gone");
    d.pressed[int(Btn::Menu)] = d.pressed[int(Btn::Thumbstick)] = false;
    d.pressed[int(Btn::DpadLeft)] = true;
    CHECK(d.Frame(false, true, 105) == Sent{"left/dpad_left 1"}, "the left hand's");
    d.pressed[int(Btn::DpadLeft)] = false;
    CHECK(d.Frame(false, true, 105.1) == Sent{"left/dpad_left 0"}, "...let go");

    // The helper's queue full: each is said again until it's in, in order, and it acts on every press.
    Helper slow;
    slow.buttons.Bind("right/b");
    double t = 110;
    auto step = [&](bool pressed, bool full, bool inGame = false) {
        d.pressed[int(Btn::B)] = pressed, d.full = full;
        d.Frame(true, true, t += 0.1);
        for (const std::string &m : d.whole) slow.buttons.Hand(m.c_str(), t);
        return slow.Frame(t, inGame);
    };
    CHECK(step(true, true).empty() && step(true, false) == Sent{"right/b 1"}, "a press there was no room for: on the next frame");
    CHECK(step(false, true).empty() && step(false, false) == Sent{"right/b 0"}, "...a release, the same");
    CHECK(step(true, false) == Sent{"right/b 1"} && step(false, true).empty(), "a release that isn't in");
    CHECK(step(true, true).empty() && step(true, false) == (Sent{"right/b 0", "right/b 1"}), "...pressed again: the release, then the press");
    CHECK(step(false, false) == Sent{"right/b 0"} && step(false, false).empty(), "...and let go");
    CHECK(step(true, true).empty() && step(false, false).empty(), "a press over before there was room: nothing");
    CHECK(step(true, true, true).empty() && step(true, false).empty() && step(false, false).empty(),
          "a press in a game, in only once the game is gone: still the game's");
    for (bool full : {false, true}) {   // ...and with no word from the helper between the press and the game's end
        slow.Frame(t += 0.1, true);
        d.pressed[int(Btn::B)] = true, d.full = full;
        d.Frame(true, true, t += 0.002);
        for (const std::string &m : d.whole) slow.buttons.Hand(m.c_str(), t + 0.006);
        CHECK(slow.Frame(t += 0.006).empty() && step(true, false).empty() && step(false, false).empty(), "a press as the game ends: the game's");
    }
    CHECK(step(true, false) == Sent{"right/b 1"} && step(false, false) == Sent{"right/b 0"}, "...the next one is Frametop's");

    // Every button a hand's chord can press reaches the helper by a name it reads, on that hand.
    Helper h;
    h.buttons.Bind("*");
    for (const fthand::BtnName &n : fthand::kBtnNames)
        for (bool right : {false, true}) {
            const Btn b = right ? n.right : n.left;
            if (b == Btn::None || b == Btn::Stick || b == Btn::System) continue;
            Driver one;
            one.pressed[int(b)] = true;
            const Sent down = one.Frame(right, true, 1);
            CHECK(down.size() == 1 && h.buttons.Hand(down[0].c_str(), 1), "%s on the %s hand: %s", n.name,
                  right ? "right" : "left", down.empty() ? "nothing" : down[0].c_str());
            one.pressed[int(b)] = false;
            CHECK(one.Frame(right, true, 1.1).size() == 1, "%s let go", n.name);   // (so it says nothing as it goes)
        }
    d.Frame(true, false, 106), d.Frame(false, false, 106);   // (all let go: its destructor would tell the running helper)
}

}  // namespace

int main() {
    HandPresses();
    Games();
    QuickTaps();
    OneSource();
    Taken();
    Capture();
    HandHolding();
    SteamVROrigins();
    DriverMessages();
    if (failures) {
        std::printf("%d failure(s)\n", failures);
        return 1;
    }
    std::printf("mappedbuttons-test: all passed\n");
    return 0;
}
