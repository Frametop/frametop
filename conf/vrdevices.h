// Which of SteamVR's controllers are controllers in someone's hand. SteamVR lists three kinds of
// device as controllers that aren't:
//   - ft_pointer, Frametop's 3D mouse (pointer/driver);
//   - fht_hand, UmeFrame's tracked bare hands (hands/README.md, "UmeFrame"), whose pose follows the
//     hand's aim;
//   - Frametop's own hand controllers (pointer/driver/hands): the Frame's controller type, so games
//     take them, told apart by their model number.
// A bare hand moving is no controller being picked up, and it's always at the palm.
//
// Header only and free of OpenVR: callers pass Prop_ControllerType_String and Prop_ModelNumber_String.
#pragma once

#include <cstring>

namespace ftdev {

constexpr const char *kPointerType = "ft_pointer";   // pointer/driver/driver_ft_pointer.cpp
constexpr const char *kUmeFrameHandType = "fht_hand";   // UmeFrame's driver (its STEAMVR_DRIVER.md, in UmeFrame's repository)
constexpr const char *kFrametopHandModel = "Frametop hand";   // pointer/driver/hands/handdevice.cpp

inline bool IsPointer(const char *type) { return std::strcmp(type, kPointerType) == 0; }
inline bool IsUmeFrameHand(const char *type) { return std::strcmp(type, kUmeFrameHandType) == 0; }
inline bool IsFrametopHand(const char *model) { return std::strcmp(model, kFrametopHandModel) == 0; }
// A tracked bare hand as a controller: UmeFrame's, or Frametop's.
inline bool IsBareHand(const char *type, const char *model) { return IsUmeFrameHand(type) || IsFrametopHand(model); }
// A controller someone holds: anything but those.
inline bool IsHeld(const char *type, const char *model) { return !IsPointer(type) && !IsBareHand(type, model); }

}   // namespace ftdev
