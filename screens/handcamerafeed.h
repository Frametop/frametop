// The camera hands' feed (handcamera.h): the frames a hand is drawn from. It holds the calibrated
// cameras (the tracking ones read once, the colour module's two when ft-camd's ring has them),
// ft-camd's ring of their frames, which ring camera each is (ft-hands' sides.json and the ring's own
// colour pair, read on handoff and every 2 s), a texture per camera (two for a colour one) and the look (the
// camera command). It also asks ft-camd for the colour cameras' frames while hands are drawn
// (Ask): ft-camd copies none unasked.
//
// `Gpu` is ft-handview's GPU part: CamTexture(w, h) makes a grey texture and
// Upload(tex, w, y0, y1, rows) puts rows of a frame into it; CamTexture2 and Upload2 are the same
// for a texture of two-byte pixels (a colour frame's Cb,Cr pairs). A template, so this file makes
// no GPU call of its own and the tests can hand it a stand-in.
#pragma once

#include "handcamerafit.h"
#include "handcamerachroma.h"
#include "handcameraarm.h"
#include "handlensfitfile.h"

namespace handcamera {

struct Feed {
    Params params;
    Calibration *calibration = nullptr;
    Ring ring;
    std::vector<Cam> cams;                 // the tracking cameras first, then the colour pair
    std::vector<unsigned> tex, tex2;       // each camera's texture; a colour one's Cb,Cr (0: none)
    int primary[2][2] = {{-1, -1}, {-1, -1}};   // each side's camera last drawn from: [0] tracking, [1] colour
    // Each side's gain for its two pictures, eased (SmoothGain): the palm's brightness read off one
    // frame jumps (a finger over the patch, another camera taking over), and with it the whole hand's
    // brightness flickered (a 2026-12-09 report: "the hand passthrough image's brightness flickers").
    float gainNow[2][2] = {{0, 0}, {0, 0}};
    int64_t gainAt[2][2] = {{0, 0}, {0, 0}};
    int missed = 0;              // hands frames no camera had the picture of (the caller's count to clear)
    int repeats = 0, lensChanges = 0;
    double sumSkewMs = 0;
    int inColour = 0;            // ...and those drawn from the colour cameras (the same)
    int greyOut = 0, greyLate = 0;   // ...and from the tracking ones while the colour ones run: no colour camera saw the hand, or had a frame from then
    // Each side's colour, eased (Vivid): a picture from the colour cameras after a grey one fades in.
    float vividNow[2] = {0, 0};
    int64_t vividAt[2] = {INT64_MIN / 2, INT64_MIN / 2};
    bool loaded = false, failed = false;
    int64_t namesAt = INT64_MIN / 2;
    // Retain the two primary uploads for matching without copying them.
    std::vector<uint8_t> rows, colourRows, spare;
    ColourAlignmentHistory history[2];
    // Each colour lens's offset, kept across lens changes, and the slow fit (handlensfit.h).
    lensfit::Lenses lenses;
    std::string lensFile = lensfit::FilePath();
    std::vector<uint8_t> sampleRows;   // the second colour lens's rows on a sampled frame
    int64_t fitLoggedAt = INT64_MIN / 2;
    const char *why = "no camera ring (ft-camd)";
    // the colour pair: the size its calibration was read for, and the ask
    int colourW = 0, colourH = 0;
    ColorAlignment alignment;
    int colourFailures = 0;
    int askedFps = 0;
    int64_t askedAt = INT64_MIN / 2, drawnAt = INT64_MIN / 2;
    std::string askFile = RunDir() + "/color-fps.view";

    ~Feed() {
        if (askedFps) unlink(askFile.c_str());
    }

    // Camera availability never changes the wearer's preference. Turning
    // colour back on also retries a module that was still starting up.
    bool SetLook(const char *command) {
        const bool wasColour = params.colour;
        if (!Command(command, params)) return false;
        if (params.colour != wasColour) {
            for (auto &h : history) h = {};
            if (params.colour) {
                namesAt = INT64_MIN / 2;
                colourFailures = 0;
            }
        }
        return true;
    }

    // Ready to draw: the calibration, the ring and its names.
    template <class Gpu>
    bool Ready(Gpu &gpu, int64_t now, const std::string &dir = RunDir()) {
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
                tex2.push_back(0);
            }
            loaded = true;
        }
        if (failed) return false;
        bool remapped;
        if (!ring.Check(dir + "/cam-ring", &remapped)) {
            for (Cam &c : cams) c.ring = -1;
            why = "no camera ring (ft-camd)";
            return false;
        }
        // Night vision can replace the ring between two draws. Its camera
        // indices may be different even when the camera count is the same.
        if (remapped) {
            for (auto &h : history) h = {};
            colourFailures = 0;
        }
        if (remapped || now - namesAt >= 2'000'000'000) {
            namesAt = now;
            const auto names = RingNames(ReadFile(dir + "/sides.json"));
            for (Cam &c : cams) {
                if (c.colour) continue;
                const auto it = names.find(c.name);
                c.ring = it == names.end() ? -1 : ring.Find(it->second);
            }
            Colour(gpu);
        }
        return true;
    }

    // The colour pair: which ring cameras they are now (-1: not there), calibrated for the size
    // the ring has them at when first seen.
    template <class Gpu>
    void Colour(Gpu &gpu) {
        int left = -1, right = -1;
        const bool pair = ColourPair(ring.hdr(), &left, &right);   // (or one alone: the other -1)
        const int one = left >= 0 ? left : right;
        const int w = pair ? int(ring.hdr()->cams[one].width) : 0, h = pair ? int(ring.hdr()->cams[one].height) : 0;
        // Bound retries of a slow EEPROM read to three discovery ticks
        // per connection. A transient failure at boot used to last all session.
        if (pair && !colourW && colourFailures < 3) {
            std::map<std::string, Camera> cal;
            std::string err, how;
            if (!load_color_calibration(cal, "passthrough_left", "passthrough_right", false, w, h, err, &how, &alignment)) {
                std::fprintf(stderr, "handview: camera hands: no colour (%s)\n", err.c_str());
                ++colourFailures;
            } else {
                for (const char *n : {"passthrough_left", "passthrough_right"}) {
                    Cam c;
                    c.name = n, c.cal = cal[n], c.colour = true;
                    // the lens's circle is wider than the picture: its edges end it (the shader's own check)
                    c.usable = 0.75 * std::max(w, h);
                    cams.push_back(c);
                    tex.push_back(gpu.CamTexture(w, h));
                    tex2.push_back(gpu.CamTexture2(w / 2, h / 2));
                }
                colourW = w, colourH = h;
                std::printf("handview: camera hands: the colour cameras too, %d x %d, placed by %s\n", w, h, how.c_str());
                LoadLensFit();
            }
        }
        // (another size than they were calibrated for: ft-camd restarted with another --color-scale)
        const bool fits = pair && w == colourW && h == colourH;
        Camera *sr = nullptr, *cl = nullptr, *cr = nullptr;
        for (Cam &c : cams) {
            if (c.name == "slam_right") sr = &c.cal;
            if (!c.colour) continue;
            const bool isLeft = c.name == "passthrough_left";
            c.ring = !fits ? -1 : isLeft ? left : right;
            (isLeft ? cl : cr) = &c.cal;
        }
        // On the existing two-second discovery tick, before sampling either hand. What was learned
        // about each lens moves with it (Rebase): clearing it made each refresh a step.
        if (fits && params.colour && sr && cl && cr) {
            const Camera was[2] = {*cl, *cr};
            if (alignment.refresh(*sr, *cl, *cr)) {
                Rebase(was[0], *cl);
                Rebase(was[1], *cr);
                std::printf("handview: refreshed both colour camera poses from XRService\n");
            }
        }
    }

    // The colour cameras are in the ring, and wanted.
    bool HasColour() const {
        if (!params.colour) return false;
        for (const Cam &c : cams)
            if (c.colour && c.ring >= 0) return true;
        return false;
    }

    // Match the tracking cadence while drawing. After a brief loss keep the
    // cameras warm at half rate for the rest of the minute, since starting
    // them again takes about half a second. Refresh the request once a second.
    void Ask(int64_t now, bool on, bool drawing) {
        if (drawing) drawnAt = now;
        const int64_t idle = now - drawnAt;
        const int fps = !on || !HasColour() || idle >= kColourIdle ? 0 : idle < 2'000'000'000 ? 60 : 30;
        if (fps && (fps != askedFps || now - askedAt >= 1'000'000'000)) {
            if (FILE *f = std::fopen(askFile.c_str(), "w")) {
                std::fprintf(f, "%d\n", fps);
                std::fclose(f);
                askedFps = fps;
            }
            askedAt = now;
        } else if (!fps && askedFps) {
            unlink(askFile.c_str());
            askedFps = 0;
        }
    }

    // The two cameras that see h best (seen with the head at `head`), their frames taken nearest
    // captureNs (CLOCK_MONOTONIC; rawOff = RAW - MONOTONIC) uploaded: false if no camera has it.
    // From the colour cameras when one of them sees the hand and has a frame from then, else from
    // the tracking cameras. A colour picture is keyed by the tracking cameras' frame from captureNs
    // (use[2] and [3], when they have it), and goes on as theirs past its own edge: a hand with any
    // point in the colour picture is drawn from it, so one at the edge doesn't flash between the two.
    template <class Gpu>
    bool Take(Gpu &gpu, int side, const handcut::Hand &h, const Mat &head, int64_t captureNs, int64_t rawOff, Use use[kUses]) {
        use[2] = use[3] = Use{};
        if (HasColour() && From(gpu, true, side, h, head, captureNs, rawOff, use)) {
            Use &a = use[0];
            auto &previous = history[side];
            sumSkewMs += std::abs(a.dequeueDeltaNs) * 1e-6;
            if (previous.time && captureNs > previous.time && captureNs - previous.time < 120'000'000) {
                if (previous.rgb != a.camera) ++lensChanges;
                else if (previous.exposure == a.dequeuedNs) ++repeats;
            }
            // One new exposure in fifteen measures both lenses (handlensfit.h). The second lens's
            // rows are in `spare` until the tracking frame is read into it: keep them.
            const bool due = lenses.Due(side, a.dequeuedNs);
            const bool second = due && use[1].ok && use[1].colour;
            if (second) sampleRows = spare;
            if (From(gpu, false, side, h, head, captureNs, rawOff, use + 2)) {
                const Use &ir = use[2];
                const Cam &lens = cams[a.camera];
                const int first = int(a.rows[0]), last = int(a.rows[1]);
                const LumaPlane irPlane{cams[ir.camera], rows, int(ir.rows[0]), int(ir.rows[1])};
                const auto measured = RegisterColour({lens, colourRows, first, last}, irPlane, head, h);
                const V2 shift = previous.Update(measured, a, ir.camera, head, h, captureNs, lens, params.lagMs,
                                                 lenses.For(a.camera, ir.camera, captureNs));
                lenses.Learn(a.camera, ir.camera, previous.bias, measured.strength, captureNs);
                // Both eyes use the same exposure. Move its lookup only,
                // never the tracked hand or the underlying calibration.
                a.f[2] += float(shift[0]);
                a.f[3] += float(shift[1]);
                if (params.key) a.edge = ColourEdge(lens, head, h, colourRows, first, last, shift);
                // Measured against the uncorrected calibration, from a still hand two cameras see,
                // so neither the correction nor the motion between exposures is learned back.
                if (due && h.stereo && norm(previous.velocity) < kStillMps) {
                    Measure(a.camera, ir.camera, measured, head, h, captureNs);
                    if (second)
                        Measure(use[1].camera, ir.camera,
                               RegisterColour({cams[use[1].camera], sampleRows, int(use[1].rows[0]), int(use[1].rows[1])}, irPlane, head, h),
                               head, h, captureNs);
                }
            } else history[side] = {};
            use[0].vivid = use[1].vivid = Vivid(side, true, captureNs);
            return ++inColour, true;
        }
        history[side] = {};
        Vivid(side, false, captureNs);
        if (HasColour()) ++(outOfColour ? greyOut : greyLate);
        if (From(gpu, false, side, h, head, captureNs, rawOff, use)) return true;
        return ++missed, why = "no camera frame", false;
    }

    // Call before taking the next hand: rows holds the primary tracking exposure.
    handcut::Hull Arm(const handcut::Hand &h, const Mat &head, Use use[kUses]) const {
        Use &ir = use[0].colour ? use[2] : use[0];
        if (!Resolve(params) || !ir.ok) return {};
        return ArmHull(h, head, {cams[ir.camera], rows, int(ir.rows[0]), int(ir.rows[1])}, &ir.armLight);
    }

    // `camera lensfit off|measure|apply|reset|state` (handlensfit.h). False: not one of those.
    bool LensCommand(const char *word, std::string &reply) {
        lensfit::Mode m;
        if (!std::strcmp(word, "state")) return reply = "ok " + LensLine(), true;
        if (!std::strcmp(word, "reset")) {
            lenses.Reset();
            for (auto &h : history) h = {};
            reply = lensfit::WriteFile(lensFile, alignment.serial, {}) ? "ok" : "error can't remove " + lensFile;
            return true;
        }
        if (!lensfit::ParseMode(word, &m)) return false;
        lenses.mode = m;
        return reply = "ok", true;
    }

    std::string LensLine() const {
        std::vector<std::string> names;
        for (const Cam &c : cams) names.push_back(c.name);
        return lensfit::Line(lenses, names);
    }

private:
    // How long the colour cameras' frames are asked for after the last hand drawn.
    static constexpr int64_t kColourIdle = 60'000'000'000;
    // How far a colour frame may be from its tracking frame (both by when they were dequeued). They normally
    // come 17 ms apart, and the one nearest may still be on its way: within 25 ms, as it was until 2026-12-10, a
    // frame a little late left the hand grey for one picture, a flash.
    static constexpr int64_t kColourWithin = 60'000'000;
    // A hand counts as in the colour picture with this many of its points there (the rest of it is drawn grey).
    static constexpr int kColourPoints = 1;
    bool outOfColour = false;   // From's last colour try: no colour camera saw the hand
    // Below this (m/s, the palm against the head) a hand counts as still for the lens fit: the
    // two cameras' moments apart then move it a fraction of a pixel.
    static constexpr double kStillMps = 0.1;

    // A sampled frame's measurement of colour lens rgb against tracking camera ir.
    void Measure(int rgb, int ir, const ColourMatch &m, const Mat &head, const handcut::Hand &h, int64_t now) {
        if (!(m.strength > 0) || rgb < 0) return;
        const Cam &lens = cams[rgb];
        const Spot palm = See(lens, head, h.p[9]);
        if (!palm.ok) return;
        lensfit::Sample s;
        s.offset = m.offset, s.strength = m.strength;
        s.u = palm.x / lens.cal.width, s.v = palm.y / lens.cal.height;
        s.depth = norm(RoomToHead(head, h.p[9]));
        const double t = std::tan(lensfit::kMaxDeg * M_PI / 180);
        const int did = lenses.Add(rgb, ir, s, {lens.cal.fx * t, lens.cal.fy * t});
        if (did & lensfit::Lenses::kChanged) SaveLensFit();
        if (did && (did & lensfit::Lenses::kChanged || now - fitLoggedAt >= 60'000'000'000)) {
            fitLoggedAt = now;
            std::printf("handview: %s\n", LensLine().c_str());
        }
    }

    // XRService moved a colour lens from `was` to `now`: what was learned about it moves by what that
    // does to a point 40 cm along its axis, so it still points at the same picture.
    void Rebase(const Camera &was, const Camera &now) {
        int rgb = -1;
        for (size_t i = 0; i < cams.size(); ++i)
            if (&cams[i].cal == &now) rgb = int(i);
        if (rgb < 0) return;
        const V3 p = was.origin + V3{was.R[0][2], was.R[1][2], was.R[2][2]} * .4;
        double d0 = 0, d1 = 0;
        const V2 a = was.project(p, &d0), b = now.project(p, &d1);
        if (!(d0 > .04 && d1 > .04)) return;
        const V2 delta = a - b;
        lenses.Rebase(rgb, delta);
        for (auto &h : history)
            if (h.rgb == rgb) h.bias = h.bias + delta, h.shift = h.shift + delta, h.home = h.home + delta;
    }

    int Index(const std::string &name) const {
        for (size_t i = 0; i < cams.size(); ++i)
            if (cams[i].name == name) return int(i);
        return -1;
    }

    // The applied corrections from the file, once the colour lenses are known.
    void LoadLensFit() {
        int n = 0;
        for (const lensfit::Saved &s : lensfit::ReadFile(lensFile, alignment.serial)) {
            const int rgb = Index(s.rgb), ir = Index(s.ir);
            if (rgb < 0 || ir < 0 || !cams[rgb].colour || cams[ir].colour) continue;
            const Camera &c = cams[rgb].cal;
            lenses.Restore(rgb, ir, {s.angle[0] * c.fx, s.angle[1] * c.fy}, s.hasPrevious,
                           {s.previous[0] * c.fx, s.previous[1] * c.fy});
            ++n;
        }
        if (n) std::printf("handview: camera hands: %d colour lens corrections from %s (used with lensfit apply)\n", n, lensFile.c_str());
    }

    void SaveLensFit() {
        std::vector<lensfit::Saved> out;
        for (const auto &[key, p] : lenses.pairs()) {
            if (!p.hasApplied) continue;
            const Camera &c = cams[key.first].cal;
            lensfit::Saved s;
            s.rgb = cams[key.first].name, s.ir = cams[key.second].name;
            s.angle = {p.applied[0] / c.fx, p.applied[1] / c.fy};
            s.hasPrevious = p.hasPrevious;
            s.previous = {p.previous[0] / c.fx, p.previous[1] / c.fy};
            out.push_back(s);
        }
        if (!lensfit::WriteFile(lensFile, alignment.serial, out))
            std::fprintf(stderr, "handview: camera hands: couldn't write %s\n", lensFile.c_str());
    }

    // A side's colour (0 to 1) for a picture taken at `at`, from the colour cameras or not: over a quarter second
    // in after grey ones and out while they last. A side not drawn for 0.3 s starts as its first picture is.
    float Vivid(int side, bool colour, int64_t at) {
        static constexpr double kFade = 0.25;
        float &v = vividNow[side & 1];
        int64_t &was = vividAt[side & 1];
        const double dt = (at - was) / 1e9;
        if (dt < 0 || dt > 0.3) v = colour ? 1.f : 0.f;
        else v = std::clamp(v + float((colour ? dt : -dt) / kFade), 0.f, 1.f);
        was = at;
        return v;
    }

    // The gain eased toward this frame's over about kGainTau (a quarter second); a side's first
    // picture, or one after a second without, takes it at once.
    float SmoothGain(int side, int k, float target, int64_t now) {
        static constexpr double kGainTau = 0.25;
        float &g = gainNow[side & 1][k & 1];
        int64_t &at = gainAt[side & 1][k & 1];
        const double dt = (now - at) / 1e9;
        if (g <= 0 || dt < 0 || dt > 1.0) g = target;
        else g += float((target - g) * (1 - std::exp(-dt / kGainTau)));
        at = now;
        return g;
    }

    // When XRService dequeued the tracking cameras' frames taken at captureNs: what a colour frame
    // is matched by (its own capture time is on another clock).
    bool Dequeued(int64_t captureNs, int64_t rawOff, int64_t *dequeued) const {
        int64_t at = 0;
        for (const Cam &c : cams)
            if (!c.colour && c.ring >= 0 && ring.Read(c.ring, captureNs, rawOff, 0, 0, nullptr, &at, dequeued)) return true;
        return false;
    }

    template <class Gpu>
    bool From(Gpu &gpu, bool colour, int side, const handcut::Hand &h, const Mat &head, int64_t captureNs, int64_t rawOff, Use use[2]) {
        const float reach = Reach(params) + 0.004f;   // the rows to take hold the surface as fat as it's drawn
        int best[2] = {-1, -1}, span[FH_RING_MAX_CAMS][2] = {};
        double score[2] = {-1, -1};
        for (int ci = 0; ci < int(cams.size()) && ci < FH_RING_MAX_CAMS; ++ci) {
            if (cams[ci].ring < 0 || cams[ci].colour != colour) continue;
            double sc = Score(cams[ci], h, head, reach, params.wrist[1], &span[ci][0], &span[ci][1], colour ? kColourPoints : 15,
                              params.arm && h.hasElbow ? h.elbow : nullptr);
            if (sc < 0) continue;
            if (ci == primary[colour][side]) sc += 2;   // stay with the camera it had unless another is clearly better
            // ...and a colour lens nothing is known about yet has to be better still: its picture's
            // offset starts from one match there.
            else if (colour && primary[1][side] >= 0 && lenses.For(ci, history[side].ir, captureNs).confidence < .3) sc -= 1;
            if (sc > score[0]) best[1] = best[0], score[1] = score[0], best[0] = ci, score[0] = sc;
            else if (sc > score[1]) best[1] = ci, score[1] = sc;
        }
        int64_t dequeued = 0;
        if (colour) outOfColour = best[0] < 0;
        if (colour && (best[0] < 0 || !Dequeued(captureNs, rawOff, &dequeued))) return false;
        for (int k = 0; k < 2; ++k) {
            use[k] = Use{};
            if (best[k] < 0) continue;
            const Cam &c = cams[best[k]];
            int y0 = span[best[k]][0], y1 = span[best[k]][1];
            int64_t at = 0;
            const bool first = k == 0 || !use[0].ok;
            auto &pixels = !first ? spare : (colour ? colourRows : rows);
            // The second colour lens is drawn with its pair's own offset (handlensfit.h); it had none,
            // so where the shader turned to it near the first one's edge the hand stepped.
            const V2 own = colour && !first ? lenses.For(best[k], history[side].ir, captureNs).offset : V2{};
            if (colour) {
                // Include the offset too. The search radius can shrink between frames while the
                // correction settles. The second lens gets the same room: the sampler measures it.
                const int reachPx = kSearchSteps * SearchStep(See(c, head, h.p[9]).perM);
                const int pad = std::max(reachPx, int(std::ceil(std::abs(first ? history[side].shift[1] : own[1]))));
                y0 = std::max(0, y0 - pad);
                y1 = std::min(c.cal.height, y1 + pad);
                // whole pairs of rows: a row of Cb,Cr goes with two of Y
                y0 &= ~1, y1 = std::min(y1 + 1, c.cal.height) & ~1;
                if (!ring.ReadColour(c.ring, dequeued + int64_t(params.lagMs * 1e6), y0, y1, pixels, &at, kColourWithin)) continue;
                gpu.Upload(tex[best[k]], c.cal.width, y0, y1, pixels.data());
                gpu.Upload2(tex2[best[k]], c.cal.width / 2, y0 / 2, y1 / 2, pixels.data() + size_t(y1 - y0) * c.cal.width);
            } else {
                if (!ring.Read(c.ring, captureNs, rawOff, y0, y1, &pixels, &at)) continue;
                gpu.Upload(tex[best[k]], c.cal.width, y0, y1, pixels.data());
            }
            Use &u = use[k];
            u.ok = true, u.tex = tex[best[k]], u.tex2 = tex2[best[k]], u.colour = colour;
            u.camera = best[k];
            if (colour) {
                u.dequeuedNs = at;
                u.dequeueDeltaNs = at - dequeued;
                if (!first && params.key) u.edge = ColourEdge(c, head, h, pixels, y0, y1, own);
            }
            RoomToCamera(c.cal, head, u.to);
            u.f[0] = float(c.cal.fx), u.f[1] = float(c.cal.fy), u.f[2] = float(c.cal.cx + own[0]), u.f[3] = float(c.cal.cy + own[1]);
            for (int i = 0; i < 4; ++i) u.k[i] = float(c.cal.k[i]);
            u.s[0] = float(c.cal.width), u.s[1] = float(c.cal.height), u.s[2] = float(c.usable);
            u.rows[0] = float(y0), u.rows[1] = float(y1);
            // a colour picture is shown as it is: no IR lights the hand in it, so there's no palm to go by
            u.palm = colour ? 0.5f : PalmBrightness(c, h, head, pixels, y0);
            if (calibration && calibration->accept[side] == captureNs && calibration->active())
                calibration->current(side).Add(c, head, h, pixels, y0, u.palm, captureNs);
            u.gain = colour ? params.colourGain : SmoothGain(side, k, Gain(params, u.palm), captureNs);
        }
        if (!use[0].ok && use[1].ok) std::swap(use[0], use[1]), std::swap(best[0], best[1]);
        if (!use[0].ok) return false;
        primary[colour][side] = best[0];
        return true;
    }
};

}  // namespace handcamera
