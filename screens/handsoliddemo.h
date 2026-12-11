// A made-up thing of the shared space's (ft-handview --snapshot --solids): a box beside each hand
// that takes in half of it, to see what it hides. Its face toward the eyes is as far off as the
// hand's middle, so what of the hand is nearer stays, and what's further goes.
#pragma once

#include "handsolids.h"

#include <unistd.h>

#include <cstdio>
#include <cstdlib>

namespace handsolids {

struct Demo {
    std::string dir;

    // False when there's nowhere to put its mesh.
    bool Make() {
        char made[] = "/tmp/ft-handview-XXXXXX";
        if (!mkdtemp(made)) return false;
        dir = made;
        Mesh m;
        for (int i = 0; i < 8; ++i) m.pos.insert(m.pos.end(), {i & 1 ? 0.5f : -0.5f, i & 2 ? 0.5f : -0.5f, i & 4 ? 0.5f : -0.5f});
        for (uint32_t a : {1u, 2u, 4u}) {   // the sides across each way, two triangles each
            const uint32_t b = a == 4 ? 1 : a * 2, c = b == 4 ? 1 : b * 2;
            for (uint32_t s : {0u, a}) m.idx.insert(m.idx.end(), {s, s + b, s + c, s + b, s + b + c, s + c});
        }
        const std::string file = EncodeMesh(m), at = dir + "/" + MeshName(1, 1);
        FILE *f = std::fopen(at.c_str(), "wb");
        const bool ok = f && std::fwrite(file.data(), 1, file.size(), f) == file.size();
        if (f) std::fclose(f);
        return ok;
    }
    ~Demo() {
        if (!dir.empty()) unlink((dir + "/" + MeshName(1, 1)).c_str()), rmdir(dir.c_str());
    }

    // What's told with a hand whose palm is at `palm`, for eyes at the room's middle looking along -z:
    // the box, `times` as far off as the hand and as much bigger.
    void At(const double palm[3], List *list, float times = 1) const {
        const float w = 0.3f * times, deep = 0.1f;
        Thing t;
        t.mesh = 1, t.count = 36, t.flags = kSolid;
        t.world[0] = t.world[5] = w, t.world[10] = deep;
        t.world[3] = float(palm[0]) * times + w / 2, t.world[7] = float(palm[1]) * times, t.world[11] = float(palm[2]) * times - deep / 2;
        for (int k = 0; k < 3; ++k) t.mid[k] = t.world[k * 4 + 3];
        t.radius = w;
        const std::string msg = Encode(1, {t});
        list->Take(msg.data(), msg.size(), 0);
    }
};

}  // namespace handsolids
