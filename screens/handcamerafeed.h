// The camera hands' feed (handcamera.h): the frames a hand is drawn from. It holds the calibrated
// cameras (read once), ft-camd's ring of their frames, which ring camera each is (ft-hands'
// sides.json, read again every 2 s), a texture per camera, the look (the camera command), and how
// far past each tracked hand to draw (handcameraedge.h).
//
// `Gpu` is ft-handview's GPU part: CamTexture(w, h) makes a grey texture and
// Upload(tex, w, y0, y1, rows) puts rows of a frame into it. A template, so this file makes no GPU
// call of its own and the tests can hand it a stand-in.
#pragma once

#include "handcamera.h"
#include "handcameraedge.h"

namespace handcamera {

struct Feed {
    Params params;
    Ring ring;
    std::vector<Cam> cams;
    std::vector<unsigned> tex;
    int primary[2] = {-1, -1};   // each side's camera last drawn from
    float behind[2] = {0, 0};    // how much of the picture round each side's fingertips the key keeps (Background, eased)
    float grow[2] = {0, 0};      // how far past each side's tracked hand to draw this frame (m)
    int missed = 0;              // hands frames no camera had the picture of (the caller's count to clear)
    bool loaded = false, failed = false;
    int64_t namesAt = INT64_MIN / 2;
    std::vector<uint8_t> rows;
    const char *why = "no camera ring (ft-camd)";

    // Ready to draw: the calibration, the ring and its names.
    template <class Gpu>
    bool Ready(Gpu &gpu, int64_t now) {
        if (!loaded && !failed) {
            std::map<std::string, Camera> cal;
            std::string err;
            if (!load_calibration(cal, err)) {
                std::fprintf(stderr, "handview: camera hands: no calibration (%s)\n", err.c_str());
                failed = true, why = "no camera calibration";
                return false;
            }
            for (const char *n : {"slam_left", "slam_right", "upper_left", "upper_right"}) {
                if (!cal.count(n)) continue;
                Cam c;
                c.name = n, c.cal = cal[n];
                c.usable = 0.47 * std::min(c.cal.width, c.cal.height);
                cams.push_back(c);
                tex.push_back(gpu.CamTexture(c.cal.width, c.cal.height));
            }
            loaded = true;
        }
        if (failed) return false;
        if (!ring.Check()) return why = "no camera ring (ft-camd)", namesAt = INT64_MIN / 2, false;
        if (now - namesAt >= 2'000'000'000) {
            namesAt = now;
            const auto names = RingNames(ReadFile(RunDir() + "/sides.json"));
            for (Cam &c : cams) {
                const auto it = names.find(c.name);
                c.ring = it == names.end() ? -1 : ring.Find(it->second);
            }
        }
        return true;
    }

    // The two cameras that see h best (seen with the head at `head`), their frames taken nearest
    // captureNs (CLOCK_MONOTONIC; rawOff = RAW - MONOTONIC) uploaded, and grow[side] set for them:
    // false if no camera has it. `other`: the other hand, or null.
    template <class Gpu>
    bool Take(Gpu &gpu, int side, const handcut::Hand &h, const handcut::Hand *other, const Mat &head, int64_t captureNs,
              int64_t rawOff, Use use[2]) {
        // the rows to take hold the surface at its fattest and the probes round the fingertips
        const float reach = std::max(params.grow, edge::kProbe) + 0.004f;
        int best[2] = {-1, -1}, span[4][2] = {};
        double score[2] = {-1, -1};
        for (int ci = 0; ci < int(cams.size()) && ci < 4; ++ci) {
            if (cams[ci].ring < 0) continue;
            double sc = Score(cams[ci], h, head, reach, params.wrist[1], &span[ci][0], &span[ci][1]);
            if (sc < 0) continue;
            if (ci == primary[side]) sc += 2;   // stay with the camera it had unless another is clearly better
            if (sc > score[0]) best[1] = best[0], score[1] = score[0], best[0] = ci, score[0] = sc;
            else if (sc > score[1]) best[1] = ci, score[1] = sc;
        }
        float kept[2] = {-1, -1};
        for (int k = 0; k < 2; ++k) {
            use[k] = Use{};
            if (best[k] < 0) continue;
            const Cam &c = cams[best[k]];
            const int y0 = span[best[k]][0], y1 = span[best[k]][1];
            int64_t at = 0;
            if (!ring.Read(c.ring, captureNs, rawOff, y0, y1, rows, &at)) continue;
            gpu.Upload(tex[best[k]], c.cal.width, y0, y1, rows.data());
            Use &u = use[k];
            u.ok = true, u.tex = tex[best[k]];
            RoomToCamera(c.cal, head, u.to);
            u.f[0] = float(c.cal.fx), u.f[1] = float(c.cal.fy), u.f[2] = float(c.cal.cx), u.f[3] = float(c.cal.cy);
            for (int i = 0; i < 4; ++i) u.k[i] = float(c.cal.k[i]);
            u.s[0] = float(c.cal.width), u.s[1] = float(c.cal.height), u.s[2] = float(c.usable);
            u.rows[0] = float(y0), u.rows[1] = float(y1);
            u.palm = PalmBrightness(c, h, head, rows, y0);
            u.gain = Gain(params, u.palm);
            kept[k] = Background(c, h, other, head, rows, y0, u.palm, params);
        }
        if (!use[0].ok && use[1].ok) std::swap(use[0], use[1]), std::swap(best[0], best[1]), std::swap(kept[0], kept[1]);
        if (!use[0].ok) return ++missed, why = "no camera frame", false;
        primary[side] = best[0];
        // eased over a few frames, so the outline doesn't jump as a probe crosses something
        const float now = kept[0] >= 0 ? kept[0] : kept[1];
        if (now >= 0) behind[side] += (now - behind[side]) * 0.25f;
        grow[side] = Grow(params, behind[side]);
        return true;
    }
};

}  // namespace handcamera
