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
    CHECK(h.buttons.Bind(" right/b left/dpad_left") == "left/dpad_left right/b (outside games)", "vrbind");
    CHECK(h.Frame(1).empty(), "nothing down");
    CHECK(h.buttons.Hand(" right/b 1", 1.0), "a hand's press parses");
    CHECK(h.Frame(1.0) == Sent{"right/b 1"}, "a hand's press of a mapped button goes to the relay");
    CHECK(h.buttons.Hand("right/b 1", 1.5) && h.Frame(1.5).empty(), "said again while down: no second press");
    CHECK(h.buttons.Hand("right/b 0", 1.6) && h.Frame(1.6) == Sent{"right/b 0"}, "its release");
    CHECK(h.buttons.Hand("left/dpad_left 1", 2) && h.Frame(2) == Sent{"left/dpad_left 1"}, "the left hand's");
    CHECK(h.buttons.Hand("left/dpad_left 0", 2.1) && h.Frame(2.1) == Sent{"left/dpad_left 0"}, "...and its release");

    // Only mapped buttons, and only names it has.
    CHECK(h.buttons.Hand("right/y 1", 3) && h.Frame(3).empty(), "an unmapped button: nothing");
    CHECK(h.buttons.Hand("right/y 0", 3.1) && h.Frame(3.1).empty(), "...nor its release");
    CHECK(!h.buttons.Hand("left/b 1", 3) && !h.buttons.Hand("right/system 1", 3) && !h.buttons.Hand("right/b", 3) &&
              !h.buttons.Hand("", 3),
          "a button the helper doesn't read, or no state: not taken");
    CHECK(h.Frame(3.2).empty(), "...and nothing pressed");

    // A press the hand doesn't say again lets go (its release was lost); one said again stays.
    h.buttons.Hand("right/b 1", 10);
    CHECK(h.Frame(10) == Sent{"right/b 1"}, "pressed");
    CHECK(h.Frame(12.5).empty(), "held within kHandHoldS");
    h.buttons.Hand("right/b 1", 12.5);
    CHECK(h.Frame(15.25).empty(), "said again: held on");
    CHECK(h.Frame(15.5) == Sent{"right/b 0"}, "not said again for kHandHoldS: let go");

    // Unmapped while down: let go; mapped again while the hand still holds it: down again.
    h.buttons.Hand("right/b 1", 20);
    CHECK(h.Frame(20) == Sent{"right/b 1"}, "pressed");
    h.buttons.Bind("left/dpad_left");
    CHECK(h.Frame(20.1) == Sent{"right/b 0"}, "unmapped while down: released");
    h.buttons.Bind("right/b");
    CHECK(h.Frame(20.2) == Sent{"right/b 1"}, "mapped again, still held: down");
    h.buttons.Bind("-");
    CHECK(h.Frame(20.3) == Sent{"right/b 0"}, "vrbind -: released");
}

void Games() {
    Helper h;
    h.buttons.Bind("right/b");
    h.buttons.Hand("right/b 1", 1);
    CHECK(h.Frame(1, true).empty(), "in a game the mapped buttons are the game's");
    CHECK(h.Frame(1.1, false) == Sent{"right/b 1"}, "the game gone, the held button is Frametop's");
    CHECK(h.Frame(1.2, true) == Sent{"right/b 0"}, "a game starting while it's held lets it go");
    h.buttons.Hand("right/b 0", 1.3);
    CHECK(h.Frame(1.3, true).empty(), "...once");

    CHECK(h.buttons.Bind("+games right/b") == "right/b (in games too)", "vrbind +games");
    h.buttons.Hand("right/b 1", 2);
    CHECK(h.Frame(2, true) == Sent{"right/b 1"}, "+games: in a game too");
    h.buttons.Hand("right/b 0", 2.1);
    CHECK(h.Frame(2.1, true) == Sent{"right/b 0"}, "...and its release");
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
    std::vector<std::string> said;

    Sent Frame(bool right, bool connected, double now) {
        said.clear();
        link.Changes(right, connected, pressed, now, [&](const char *msg, int n) {
            const std::string m(msg, size_t(n));
            said.push_back(m.rfind("handbtn ", 0) == 0 ? m.substr(8) : "(not handbtn) " + m);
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
    CHECK(d.Frame(true, true, 101.0) == Sent{"right/b 1"}, "...but again every kRepeatS");
    CHECK(d.Frame(true, true, 101.5).empty(), "...and not between");
    d.pressed[int(Btn::B)] = false;
    CHECK(d.Frame(true, true, 101.6) == Sent{"right/b 0"}, "let go");
    CHECK(d.Frame(true, true, 102.1).empty(), "up isn't said again");
    d.pressed[int(Btn::System)] = true;
    CHECK(d.Frame(true, true, 102.2).empty(), "the system button is SteamVR's: not sent");
    d.pressed[int(Btn::System)] = false;
    d.pressed[int(Btn::Menu)] = d.pressed[int(Btn::Thumbstick)] = true;
    CHECK(d.Frame(true, true, 103) == (Sent{"right/menu 1", "right/thumbstick 1"}), "two at once");
    CHECK(d.Frame(true, false, 103.1) == (Sent{"right/menu 0", "right/thumbstick 0"}),
          "the controller gone (a real one picked up): all let go, whatever the chords say");
    CHECK(d.Frame(true, false, 104.5).empty(), "...and nothing while it's gone");
    d.pressed[int(Btn::Menu)] = d.pressed[int(Btn::Thumbstick)] = false;
    d.pressed[int(Btn::DpadLeft)] = true;
    CHECK(d.Frame(false, true, 105) == Sent{"left/dpad_left 1"}, "the left hand's");
    d.pressed[int(Btn::DpadLeft)] = false;
    CHECK(d.Frame(false, true, 105.1) == Sent{"left/dpad_left 0"}, "...let go");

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
    Capture();
    SteamVROrigins();
    DriverMessages();
    if (failures) {
        std::printf("%d failure(s)\n", failures);
        return 1;
    }
    std::printf("mappedbuttons-test: all passed\n");
    return 0;
}
