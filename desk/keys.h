// What the desk keyboard types: one key going down, up or both, by its Windows key code (layout.h's Vk).
#pragma once

#include <array>
#include <cstdint>

namespace desk {

struct Key {
    enum Kind : uint8_t { Tap, Down, Up };
    Kind kind = Tap;
    int vk = 0;
    bool shift = false;              // Tap: Shift is held (its Down went out already)
    std::array<float, 27> odds{};    // how likely the model held A-Z and ' at that press (autocorrect.h)
    bool untype = false;             // a Backspace that takes back the Space a slide began on
};

}  // namespace desk
