// Unit tests for the hand controllers' button map (pointer/driver/hands/buttonmap.h).
// Build and run: just test-c (or g++ -std=c++17 -I. pointer/tests/handbuttons-test.cpp).
#include "pointer/driver/hands/buttonmap.h"

#include <cstdio>

using namespace fthand;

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

void Defaults() {
    const ButtonMap m = ParseButtonMap("");
    CHECK(m.For(true, kIndex) == Btn::Trigger && m.For(false, kIndex) == Btn::Trigger, "index is the trigger");
    CHECK(ChordName(kIndex | kMiddle) == "index+middle" && ChordName(kFist) == "fist" && ChordName(0) == "none",
          "chords are named for the log");
    CHECK(std::string(ButtonLabel(Btn::A)) == "a" && std::string(ButtonLabel(Btn::DpadDown)) == "dpad_down" &&
              std::string(ButtonLabel(Btn::Stick)) == "stick",
          "buttons are named for the log");
    CHECK(m.For(true, kFist) == Btn::Grip, "a fist is the grip");
    CHECK(m.For(true, kMiddle) == Btn::A && m.For(false, kMiddle) == Btn::DpadDown, "middle is primary: a, dpad_down");
    CHECK(m.For(true, kRing) == Btn::B && m.For(false, kRing) == Btn::DpadLeft, "ring is secondary: b, dpad_left");
    CHECK(m.For(true, kLittle) == Btn::Menu && m.For(false, kLittle) == Btn::View, "little is menu, view");
    CHECK(m.StickChord(true) == (kIndex | kMiddle), "index+middle is the stick");
    CHECK(m.For(true, kMiddle | kRing) == Btn::Bumper, "middle+ring is the bumper");
    CHECK(m.For(true, kIndex | kRing) == Btn::None, "an unmapped chord presses nothing");
}

void RightPinches() {
    const ButtonMap m = ParseButtonMap("");
    for (bool right : {false, true}) {
        CHECK(RightPinch(kMiddle, m.For(right, kMiddle)), "the middle pinch right-clicks on the desktop");
        CHECK(RightPinch(kMiddle | kRing, m.For(right, kMiddle | kRing)), "middle + ring too");
        for (int chord : {int(kIndex), int(kRing), int(kLittle), int(kFist), kIndex | kMiddle})
            CHECK(!RightPinch(chord, m.For(right, chord)), "%s doesn't", ChordName(chord).c_str());
    }
    const ButtonMap own = ParseButtonMap("middle = trigger\nmiddle+ring = stick\nring = primary\n");
    CHECK(!RightPinch(kMiddle, own.For(true, kMiddle)) && !RightPinch(kMiddle | kRing, own.For(true, kMiddle | kRing)) &&
              !RightPinch(kRing, own.For(true, kRing)),
          "a chord you mapped presses what you picked");
}

void OverridesAndSides() {
    std::vector<std::string> errors;
    const ButtonMap m = ParseButtonMap(
        "# mine\n"
        "Index + Middle + Ring = system   # three fingers\n"
        "right.ring = y\n"
        "left.ring = dpad_up\n"
        "middle+ring = none\n"
        "pinky = thumbstick\n",
        &errors);
    CHECK(errors.empty(), "no errors (%zu)", errors.size());
    CHECK(m.For(true, kIndex | kMiddle | kRing) == Btn::System, "a three-finger chord, any case and spacing");
    CHECK(m.For(true, kRing) == Btn::Y && m.For(false, kRing) == Btn::DpadUp, "a side's own line");
    CHECK(m.For(true, kMiddle | kRing) == Btn::None, "none unmaps a default");
    const auto chords = m.Chords(true);
    for (int c : chords) CHECK(c != (kMiddle | kRing), "an unmapped chord isn't listed as mapped");
    CHECK(m.For(true, kLittle) == Btn::Thumbstick, "pinky is little");
}

void SideOnlyNames() {
    std::vector<std::string> errors;
    const ButtonMap m = ParseButtonMap("ring = a\nleft.middle = a\n", &errors);
    CHECK(m.For(true, kRing) == Btn::A, "a for both hands maps the right");
    CHECK(m.For(false, kRing) == Btn::DpadLeft, "and leaves the left as it was");
    CHECK(errors.size() == 1, "a for the left alone is an error (%zu)", errors.size());
}

void OneStickPerHand() {
    const ButtonMap m = ParseButtonMap("ring = stick\n");
    CHECK(m.StickChord(true) == kRing, "the later stick chord");
    CHECK(m.For(true, kIndex | kMiddle) == Btn::None, "takes the stick from the earlier one");
}

void BadLines() {
    std::vector<std::string> errors;
    ParseButtonMap("thumb = a\nindex = jump\nindex\nindex+index = a\nfist = stick\n", &errors);
    CHECK(errors.size() == 5, "five bad lines, five errors (%zu)", errors.size());
}

}  // namespace

int main() {
    Defaults();
    RightPinches();
    OverridesAndSides();
    SideOnlyNames();
    OneStickPerHand();
    BadLines();
    if (failures) {
        std::printf("%d failure(s)\n", failures);
        return 1;
    }
    std::printf("handbuttons-test: all passed\n");
    return 0;
}
