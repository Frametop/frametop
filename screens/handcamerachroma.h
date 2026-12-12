// Extra evidence at the edge of a colour hand. A nearby desk can be just as
// bright as a finger in infrared. Compare the two in this exposure's Cb,Cr
// plane, independently for each hand and lens. Nothing is saved in the fit.
#pragma once

#include "handcamera.h"

namespace handcamera {

// The sensor's Cb,Cr pairs follow the copied luma rows. Average a small
// patch rather than letting one noisy chroma sample decide the outline.
inline ChromaKey ColourEdge(const Cam &c, const Mat &head, const handcut::Hand &h,
                           const std::vector<uint8_t> &rows, int y0, int y1, V2 shift = {}) {
    const int w = c.cal.width, lines = y1 - y0;
    if (w < 4 || lines < 4 || (w | y0 | y1) & 1 || rows.size() < size_t(w) * (lines + lines / 2)) return {};
    auto sample = [&](double x, double y, V3 &out) {
        x += shift[0];
        y += shift[1] - y0;
        if (!(x >= .5 && x < w - 1.5 && y >= .5 && y < lines - 1.5)) return false;
        const size_t i = size_t(lines + int((y - .5) / 2)) * w + (int(x - .5) & ~1);
        for (int k : {0, 1})
            out[k] = .25 * (rows[i + k] + rows[i + k + 2] + rows[i + k + w] + rows[i + k + w + 2]);
        out[2] = rows[size_t(y + .5) * w + int(x + .5)];
        return true;
    };
    Spot joints[21];
    V3 hand[15], outside[12];
    int n = 0, m = 0;
    for (int j = 0; j < 21; ++j) {
        joints[j] = See(c, head, h.p[j]);
        const Spot &s = joints[j];
        if (!Usable(c, s)) return {};  // partial view: the other camera may have a better sample
        if (j % 4 && sample(s.x, s.y, hand[n])) ++n;  // skip wrist and exposed tips
    }
    if (n < 9) return {};
    // Step beyond the outermost joint in each direction. Skip the wrist
    // end, where the arm or watch would be mistaken for the surroundings.
    for (int i = 0; i < 12; ++i) {
        const double dx = std::cos(i * M_PI / 6), dy = std::sin(i * M_PI / 6);
        auto along = [&](int j) { return joints[j].x * dx + joints[j].y * dy; };
        int j = 0;
        for (int k = 1; k < 21; ++k)
            if (along(k) > along(j)) j = k;
        const Spot &s = joints[j];
        if (!j || along(j) - along(0) < .025 * s.perM) continue;
        if (sample(s.x + .020 * s.perM * dx, s.y + .020 * s.perM * dy, outside[m])) ++m;
    }
    if (m < 4) return {};
    auto centre = [](const V3 *points, int count) {
        V3 mid;
        for (int k : {0, 1, 2}) {
            double v[15];
            for (int i = 0; i < count; ++i) v[i] = points[i][k];
            std::nth_element(v, v + count / 2, v + count);
            mid[k] = v[count / 2];
        }
        return mid;
    };
    const V3 fg = centre(hand, n), bg = centre(outside, m);
    const V2 delta{fg[0] - bg[0], fg[1] - bg[1]};
    const double gap = norm(delta);
    if (gap < 6) return {};
    // Project onto the line joining the two colours. 0 is background,
    // 1 is hand. Downweight overlapping or inconsistent samples.
    const V2 axis = delta * (1 / (gap * gap));
    auto score = [&](V3 p) { return (p[0] - bg[0]) * axis[0] + (p[1] - bg[1]) * axis[1]; };
    int good = 0, clear = 0;
    for (int i = 0; i < n; ++i) good += score(hand[i]) >= .65;
    for (int i = 0; i < m; ++i) clear += score(outside[i]) <= .35;
    const double contrast = (gap - 6) / 7;   // ignore near-neutral sensor noise
    const double agreement = std::min(double(good) / n - .6, double(clear) / m - .5);
    const double confidence = std::clamp(std::min(contrast, 3 * agreement), 0., 1.);
    ChromaKey key;
    key.line = {float(axis[0] * 255), float(axis[1] * 255), float(score({})), float(confidence)};
    key.luma = float(std::min(fg[2], bg[2]) / 255.);
    // Don't apply the hand colour to a different-coloured sleeve.
    if (h.hasElbow) {
        for (float t : {.4f, .55f, .7f}) {
            float p[3];
            for (int k = 0; k < 3; ++k) p[k] = h.p[0][k] + t * (h.elbow[k] - h.p[0][k]);
            const Spot s = See(c, head, p);
            V3 uv;
            if (Usable(c, s) && sample(s.x, s.y, uv) && score(uv) >= .65) key.arm += 1.f / 3;
        }
    }
    return key;
}

}  // namespace handcamera
