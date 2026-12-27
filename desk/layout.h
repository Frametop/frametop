// Where everything on the desk is: the keys Meta's typing model knows (its layout 2, a plain keyboard of 19 mm
// keys), the row of shortcuts above them, the touchpad beside them and the handle on their other side. Millimetres
// in the keyboard's frame: x right, y towards you, from between G and H.
// The keys' places are UmeFrame's table (MIT, github.com/Minty245/UmeFrame, include/fht/keyboard_view.h). Esc and the
// arrows aren't in it: the model types them, but where Meta puts them isn't known.
#pragma once

#include <algorithm>
#include <cmath>

namespace desk {

struct Area {
    float x, y, w, h;   // centre and size
};
// How far (mm) a point is outside an area; 0 inside.
inline float outside(const Area &a, float x, float y) {
    return std::hypot(std::max(0.0f, std::fabs(x - a.x) - a.w / 2), std::max(0.0f, std::fabs(y - a.y) - a.h / 2));
}

// Windows virtual-key codes, the model's own alphabet
enum Vk { kBackspace = 8, kTab = 9, kEnter = 13, kShift = 16, kCtrl = 17, kAlt = 18, kCaps = 20, kEsc = 27, kSpace = 32,
          kLeft = 37, kUp = 38, kRight = 39, kDown = 40, kSuper = 91, kQuote = 222 };

struct KeyPlace {
    int vk;
    const char *label, *shifted;   // "": a letter or a key with one label
    Area at;
};
inline constexpr KeyPlace kKeys[] = {
    {192, "`", "~", {-118.75f, -38, 19, 19}}, {'1', "1", "!", {-99.75f, -38, 19, 19}}, {'2', "2", "@", {-80.75f, -38, 19, 19}},
    {'3', "3", "#", {-61.75f, -38, 19, 19}},  {'4', "4", "$", {-42.75f, -38, 19, 19}}, {'5', "5", "%", {-23.75f, -38, 19, 19}},
    {'6', "6", "^", {-4.75f, -38, 19, 19}},   {'7', "7", "&", {14.25f, -38, 19, 19}},  {'8', "8", "*", {33.25f, -38, 19, 19}},
    {'9', "9", "(", {52.25f, -38, 19, 19}},   {'0', "0", ")", {71.25f, -38, 19, 19}},  {189, "-", "_", {90.25f, -38, 19, 19}},
    {187, "=", "+", {109.125f, -38, 18.75f, 19}}, {kBackspace, "Backspace", "", {137.5f, -38, 38, 19}},
    {kTab, "Tab", "", {-114, -19, 28.5f, 19}}, {'Q', "Q", "", {-90.25f, -19, 19, 19}}, {'W', "W", "", {-71.25f, -19, 19, 19}},
    {'E', "E", "", {-52.25f, -19, 19, 19}},   {'R', "R", "", {-33.25f, -19, 19, 19}},  {'T', "T", "", {-14.25f, -19, 19, 19}},
    {'Y', "Y", "", {4.75f, -19, 19, 19}},     {'U', "U", "", {23.75f, -19, 19, 19}},   {'I', "I", "", {42.75f, -19, 19, 19}},
    {'O', "O", "", {61.75f, -19, 19, 19}},    {'P', "P", "", {80.75f, -19, 19, 19}},   {219, "[", "{", {99.625f, -19, 18.75f, 19}},
    {221, "]", "}", {118.5f, -19, 19, 19}},   {220, "\\", "|", {142.25f, -19, 28.5f, 19}},
    {kCaps, "Caps", "", {-111.625f, 0, 33.25f, 19}}, {'A', "A", "", {-85.5f, 0, 19, 19}}, {'S', "S", "", {-66.5f, 0, 19, 19}},
    {'D', "D", "", {-47.5f, 0, 19, 19}},      {'F', "F", "", {-28.5f, 0, 19, 19}},     {'G', "G", "", {-9.5f, 0, 19, 19}},
    {'H', "H", "", {9.5f, 0, 19, 19}},        {'J', "J", "", {28.5f, 0, 19, 19}},      {'K', "K", "", {47.5f, 0, 19, 19}},
    {'L', "L", "", {66.5f, 0, 19, 19}},       {186, ";", ":", {85.5f, 0, 19, 19}},     {kQuote, "'", "\"", {104.375f, 0, 18.75f, 19}},
    {kEnter, "Enter", "", {135.125f, 0, 42.75f, 19}},
    {kShift, "Shift", "", {-106.875f, 19, 42.75f, 19}}, {'Z', "Z", "", {-76, 19, 19, 19}}, {'X', "X", "", {-57, 19, 19, 19}},
    {'C', "C", "", {-38, 19, 19, 19}},        {'V', "V", "", {-19, 19, 19, 19}},       {'B', "B", "", {0, 19, 19, 19}},
    {'N', "N", "", {19, 19, 19, 19}},         {'M', "M", "", {38, 19, 19, 19}},        {188, ",", "<", {57, 19, 19, 19}},
    {190, ".", ">", {76, 19, 19, 19}},        {191, "/", "?", {94.875f, 19, 18.75f, 19}}, {kShift, "Shift", "", {130.375f, 19, 52.25f, 19}},
    {kSpace, "", "", {2.375f, 45.125f, 118.75f, 33.25f}},
};
inline constexpr float kKeysLeft = -128.25f, kKeysRight = 156.5f, kKeysTop = -47.5f, kKeysBottom = 47.5f;

// The shortcut row: taps we read ourselves (bar.h), since the model knows no keys there.
enum class Bar { Ctrl, Alt, Super, Copy, Paste, Undo };
inline constexpr const char *kBarLabels[] = {"Ctrl", "Alt", "Super", "Copy", "Paste", "Undo"};
inline constexpr int kBarKeys = 6;
inline constexpr float kBarY = -61, kBarH = 19;
inline constexpr Area bar_area(int i) {
    const float w = (kKeysRight - kKeysLeft) / kBarKeys;
    return {kKeysLeft + w * (static_cast<float>(i) + 0.5f), kBarY, w, kBarH};
}

// The touchpad on its hand's side, and the handle (a pinch on it moves everything) on the other.
inline constexpr Area pad_area(bool right) { return right ? Area{227, 0, 130, 95} : Area{-199, 0, 130, 95}; }
inline constexpr Area handle_area(bool pad_right) { return pad_right ? Area{-148, 0, 14, 44} : Area{176, 0, 14, 44}; }

inline const KeyPlace *key_place(int vk) {   // (Shift: the left one)
    for (const KeyPlace &k : kKeys)
        if (k.vk == vk) return &k;
    return nullptr;
}
// How far (mm) a point is outside VK's key, the nearer one of two; 1e9 for a key with no known place.
inline float off_key(int vk, float x, float y) {
    float off = 1e9f;
    for (const KeyPlace &k : kKeys)
        if (k.vk == vk) off = std::min(off, outside(k.at, x, y));
    return off;
}

}  // namespace desk
