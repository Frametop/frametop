// The desk keyboard's picture: see-through keys, the shortcut row, the touchpad and the handle, drawn on the CPU into one
// RGBA image that lies on the desk. Only a change draws it again.
#pragma once

#include "layout.h"

#include <array>
#include <cstdint>
#include <vector>

namespace desk {

struct Look {
    bool pad_right = true, shift = false, caps = false;
    std::array<bool, 3> latched{};   // Ctrl, Alt, Super
    int touching = 0;                // fingers on the touchpad
    bool dragging = false;           // the handle is held
    std::vector<int> lit;            // key codes; a shortcut as -1 - its number
    bool operator==(const Look &o) const {
        return pad_right == o.pad_right && shift == o.shift && caps == o.caps && latched == o.latched && touching == o.touching &&
               dragging == o.dragging && lit == o.lit;
    }
};

class Picture {
public:
    static constexpr float kPxPerMm = 4;
    static Area extent(bool pad_right);   // what the image covers, on the keyboard (mm)
    // Draws LOOK. True when the image changed.
    bool draw(const Look &look);
    const std::vector<uint8_t> &pixels() const { return px_; }   // RGBA, straight alpha, top row first
    int width() const { return w_; }
    int height() const { return h_; }

private:
    struct Paint {
        uint8_t fill[3];
        float fill_alpha;
        uint8_t line[3];
        float line_alpha;
    };
    void box(const Area &a, float inset, float radius, const Paint &p);
    void text(const char *s, float x, float y, float size_mm, const uint8_t rgb[3], float alpha);
    void key(const KeyPlace &k, const Look &look, bool lit);
    void base(const Look &look);
    int w_ = 0, h_ = 0;
    Area ext_{};
    std::vector<uint8_t> px_, base_;
    Look base_look_, shown_;
    bool have_base_ = false, have_ = false;
};

}  // namespace desk
