// Which of SteamVR's controllers are controllers in someone's hand. SteamVR lists two device
// types as controllers that aren't: ft_pointer, Frametop's 3D mouse (pointer/driver), and
// fht_hand, UmeFrame's tracked bare hands (hands/README.md, "UmeFrame"), whose pose follows the
// hand's aim. A bare hand moving is no controller being picked up, and it's always at the palm.
//
// Header only and free of OpenVR: callers pass Prop_ControllerType_String.
#pragma once

#include <cstring>

namespace ftdev {

constexpr const char *kPointerType = "ft_pointer";   // pointer/driver/driver_ft_pointer.cpp
constexpr const char *kUmeFrameHandType = "fht_hand";   // UmeFrame's driver (its docs/STEAMVR_DRIVER.md)

inline bool IsPointer(const char *type) { return std::strcmp(type, kPointerType) == 0; }
inline bool IsUmeFrameHand(const char *type) { return std::strcmp(type, kUmeFrameHandType) == 0; }
// A controller someone holds: any controller type but those two.
inline bool IsHeld(const char *type) { return !IsPointer(type) && !IsUmeFrameHand(type); }

}   // namespace ftdev
