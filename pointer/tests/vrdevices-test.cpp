// Unit tests for conf/vrdevices.h: which of SteamVR's controllers are held controllers.
// Build and run: just test-c (or g++ -std=c++17 -I. pointer/tests/vrdevices-test.cpp).
#include "conf/vrdevices.h"

#include <cstdio>

static int failures = 0;
#define CHECK(c)                                                                     \
    do {                                                                             \
        if (!(c)) std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c), ++failures; \
    } while (0)

int main() {
    // the Frame's own controllers, and any other driver's, are held
    CHECK(ftdev::IsHeld("frame_controller", "Steam Frame Controller"));
    CHECK(ftdev::IsHeld("knuckles", ""));
    CHECK(ftdev::IsHeld("", ""));
    // our 3D mouse and UmeFrame's bare hands aren't
    CHECK(ftdev::IsPointer("ft_pointer") && !ftdev::IsHeld("ft_pointer", ""));
    CHECK(ftdev::IsUmeFrameHand("fht_hand") && !ftdev::IsHeld("fht_hand", ""));
    CHECK(!ftdev::IsUmeFrameHand("ft_pointer") && !ftdev::IsPointer("fht_hand"));
    // nor Frametop's hand controllers, which take the Frame's controller type
    CHECK(ftdev::IsFrametopHand("Frametop hand") && ftdev::IsBareHand("frame_controller", "Frametop hand"));
    CHECK(!ftdev::IsHeld("frame_controller", "Frametop hand"));
    CHECK(ftdev::IsBareHand("fht_hand", "") && !ftdev::IsBareHand("ft_pointer", ""));
    // whole names only
    CHECK(ftdev::IsHeld("fht_hand_v2", "") && ftdev::IsHeld("ft_pointer2", "") && ftdev::IsHeld("x", "Frametop hands"));
    if (failures) return std::printf("%d failed\n", failures), 1;
    std::printf("vrdevices: ok\n");
    return 0;
}
