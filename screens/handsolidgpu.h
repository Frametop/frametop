// The shared space's things (handsolids.h) on ft-handview's GPU: their meshes, and drawing them as
// each eye sees them through the square a hand is drawn on (handmesh::Quad). GLES 2, in the
// caller's context.
#pragma once

#include "handmesh.h"
#include "handsolids.h"

#include <GLES2/gl2.h>

#include <map>

namespace handsolids {

class Painter {
public:
    // False with a line on stderr when the GPU can't: the hands are then drawn with nothing hiding them.
    bool Init();
    void Done();
    // The list's meshes, fetched when they're first in one, and those long out of it let go. Before Draw.
    void Keep(const List &list, int64_t nowNs, const std::string &dir = Dir());

    struct View {
        const handmesh::Quad &quad;
        const double (*eyes)[3];
        int px;               // an eye's half of the framebuffer bound: px square, the right one's after the left one's
        double farthest;      // how far off things are drawn (handmesh::EyeMatrix: 5 cm is the nearest)
    };
    // Draws those of the list with all of `flags`, each brought `nearer` metres toward the eye, in
    // black (red: `red`) as opaque as `alpha`. Into the framebuffer bound, with the depth, blend and
    // colour mask set; it leaves vertex attribute 0 on.
    void Draw(const List &list, const View &view, uint32_t flags, float nearer, float alpha, bool red = false) const;
    // "N meshes held, N unread, N failed reads, N things drawn last": whether the space's things can
    // hide a hand at all, for the status line.
    std::string Status() const;

private:
    struct Held {
        GLuint vbo = 0, ibo = 0;   // 0: its file couldn't be had (yet)
        uint32_t indices = 0;
        int64_t wantedNs = 0, triedNs = 0;
    };
    void Drop(Held &h);
    bool Fetch(Held &h, uint32_t mesh, const std::string &dir, int64_t nowNs);

    GLuint prog_ = 0;
    GLint uWorld_ = -1, uScene_ = -1, uMvp_ = -1, uEye_ = -1, uNearer_ = -1, uLo_ = -1, uHi_ = -1, uColour_ = -1;
    uint64_t session_ = 0;
    std::map<uint32_t, Held> held_;
    uint64_t failed_ = 0;      // reads that found no mesh
    mutable int drawn_ = 0;    // things drawn in the last Draw
};

// Whether either eye could see any of a thing through the square.
bool Through(const Thing &t, const handmesh::Quad &q, const double eyes[2][3]);

}  // namespace handsolids
