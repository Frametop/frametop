// Match the hand over a panel to the same hand outside it in SteamVR Room View.
#pragma once

#include "handcamera.h"
#include "handmesh.h"

namespace handcamera {

// The colour cameras are ahead of the eyes. The headset probes in
// frame-hands/notes/roomview-offset.md fit a plane about 2 m ahead, even
// for a hand at 40 cm. For each eye E, intersect camera C's ray through P
// with that plane at Q. A point on E->Q with the hand's depth variation is
// P' = P + (E-C) * (D-depth(P))/(D-depth(C)). This affine map is exact for
// the plane model. Texture lookups and hand tracking still use physical P.
inline bool RoomProjection(const std::vector<Cam> &cams, const Mat &head, const double eyes[2][3], handmesh::Reprojection &view) {
    const Camera *pair[2] = {};
    for (const Cam &c : cams) {
        if (!c.colour || c.ring < 0) continue;
        if (c.name == "passthrough_left") pair[0] = &c.cal;
        if (c.name == "passthrough_right") pair[1] = &c.cal;
    }
    if (!pair[0] || !pair[1]) return false;
    constexpr double depth = 2.0;
    double plane = depth;
    for (int i = 0; i < 3; ++i) plane -= head.m[i][2] * head.m[i][3];
    for (int e = 0; e < 2; ++e) {
        const V3 &c = pair[e]->origin;
        // No uninitialised, reversed or implausibly distant lens poses.
        if (!(c[0] * (e ? 1 : -1) > 0 && c[2] < 0 && norm(c) < .15)) return false;
        for (int i = 0; i < 3; ++i) {
            double centre = head.m[i][3];
            for (int j = 0; j < 3; ++j) centre += head.m[i][j] * c[j];
            view.camera[e][i] = centre;
            const double scale = (eyes[e][i] - centre) / (depth + c[2]);
            auto &row = view.map[e].m[i];
            for (int j = 0; j < 3; ++j) row[j] = float((i == j) + scale * head.m[j][2]);
            row[3] = float(scale * plane);
        }
    }
    return true;
}

}  // namespace handcamera
