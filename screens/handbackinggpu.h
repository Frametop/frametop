// Where a camera hand is drawn, with Room View on: over the panels and the shared space's things
// (handbacking.h), and a little way past their edges, fading out.
//
// That little way is so that no edge of theirs shows through the hand. A hand's picture is a few
// frames old when it's seen and its square is moved along with the hand (handglide.h), the head
// moves too, and what's behind is farther off, so an outline drawn just where the thing was cut
// the hand a little off where the thing is: a strip of it over the hand along one side, and none
// of the hand there (user, 2026-12-11: "fringing or improper pass-through around the edges").
// Past the edge the room's own picture has the hand, with the drawn one over it as it fades.
//
// GLES 2, in the caller's context.
#pragma once

#include "handsolidgpu.h"

#include <vector>

namespace handbacking {

// Keep a short guard for motion. A 24 mm overlap could put an entire
// second finger on top of Room View at a panel boundary.
constexpr float kPast = 0.008f;   // m past an edge, at the hand: drawn whole for half of it, gone by all

class Mask {
public:
    // For a hand's picture `eyePx` square an eye. False with a line on stderr when the GPU can't.
    bool Init(int eyePx);
    void Done();
    // Draws it, for a hand seen through `q`: `panels` (Triangles), and the things. Leaves another
    // framebuffer and viewport bound, and vertex attribute 0 on.
    void Draw(const handmesh::Quad &q, const double eyes[2][3], const std::vector<float> &panels, const handsolids::Painter &painter, const handsolids::List *things);
    // Both eyes' side by side, in its alpha: 1 where the hand's drawn. Read smoothly.
    GLuint tex() const { return tex_[1]; }

private:
    GLuint flat_ = 0, spread_ = 0, tex_[2] = {}, fbo_[2] = {}, panels_ = 0, square_ = 0;
    int px_ = 0;
};

}  // namespace handbacking
