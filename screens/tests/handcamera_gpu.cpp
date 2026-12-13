// Exercise both camera paths through ft-handview's offscreen renderer, with a known
// silhouette and no SteamVR or camera access. The ordinary colour snapshot has no IR key.
#define main ft_handview_main
#include "../handview.cpp"
#undef main

int main() {
    constexpr int res = handcamera::kCameraEyePx;
    const double eyes[2][3] = {{-0.032, 0, 0}, {0.032, 0, 0}};
    Gpu gpu;
    Output out;
    if (!gpu.Init({}, res) || !gpu.MakeOutput(out, false)) return 1;
    handcamera::Demo grey, colour;
    grey.Make(gpu);
    colour.Make(gpu, true);
    colour.use[2] = grey.use[0];
    const int w = int(grey.use[0].s[0]), h = int(grey.use[0].s[1]);
    std::vector<uint8_t> frame(w * h, 158), pixels;
    handmesh::Quad q{};
    q.size = res * .0005;   // half a millimetre per output pixel
    q.pose.m[0][0] = q.pose.m[1][1] = q.pose.m[2][2] = 1;
    auto alpha = [&](int eye, int x) {
        return pixels[4 * ((res / 2 * 2 + eye) * res + res / 2 + x) + 3];
    };
    int failed = 0;
    auto check = [&](bool ok, const char *what, int eye) {
        if (!ok) std::fprintf(stderr, "eye %d at %.2f m: %s\n", eye, q.distance, what), ++failed;
    };
    for (float distance : {0.25f, 0.45f, 0.65f}) {
        q.distance = distance;
        q.pose.m[2][3] = -distance;
        handmesh::Mesh mesh;
        // Two fingers, 16 mm across with a 4 mm gap. Even with the desk as bright
        // as the hand, most of that gap must show the panel in both eyes.
        for (float x : {-0.010f, 0.010f})
            handmesh::AddCapsule({{x, -0.04f, -distance}, {x, 0.04f, -distance}, 0.008f, 0.008f}, mesh);
        gpu.Upload(grey.use[0].tex, w, 0, h, frame.data());
        for (const auto *cam : {&grey, &colour}) {
            gpu.DrawCamera(out, mesh, q, eyes, cam->use, {}, q);
            gpu.Read(out, pixels);
            for (int e : {0, 1}) {
                check(alpha(e, -1) < 64 && alpha(e, 0) < 64, "gap filled", e);
                for (int x : {-20, 20}) check(alpha(e, x) > 245, "missing finger", e);
            }
        }
    }

    // A wide flat patch. A straight IR edge down the middle must stay there when
    // the key repairs a single dark texel on the bright side. Disable the solid
    // middle and soft edge to see the key alone. Test with the shell grown too:
    // mapping the image onto that nearer surface shifts the edge in opposite
    // directions for the two eyes.
    q.distance = 0.25;
    q.pose.m[2][3] = -0.25f;
    handmesh::Mesh patch;
    for (float y : {-0.03f, 0.03f})
        for (float x : {-0.03f, 0.03f}) patch.v.push_back({{x, y, -0.25f}, {0, 0, 1}, 0});
    patch.idx = {0, 1, 2, 2, 1, 3};
    for (int y = 0; y < h; ++y) std::fill_n(frame.data() + y * w, w / 2, 20);
    frame[(h / 2 + 1) * w + w / 2 + 15] = 20;
    gpu.Upload(grey.use[0].tex, w, 0, h, frame.data());
    handcamera::Params p;
    p.solid = -1;
    p.soft = 0;
    for (float grow : {0.f, 0.010f}) {
        p.grow = grow;
        for (const auto *cam : {&grey, &colour}) {
            gpu.DrawCamera(out, patch, q, eyes, cam->use, p, q);
            gpu.Read(out, pixels);
            for (int e : {0, 1}) {
                check(alpha(e, -2) < 32 && alpha(e, 1) > 220, "IR edge shifted", e);
                if (cam == &colour) check(alpha(e, 12) > 240, "IR speck cut through colour", e);
            }
        }
    }
    // Negative control: with the repair disabled the speck really does cut a hole.
    p.grow = p.keySpread = 0;
    gpu.DrawCamera(out, patch, q, eyes, colour.use, p, q);
    gpu.Read(out, pixels);
    for (int e : {0, 1}) check(alpha(e, 12) < 64, "missed the test speck", e);
    // The diagnostic pairs must share the same projection, with the
    // unkeyed picture showing what the live mask has discarded.
    std::vector<uint8_t> sheet;
    const int rows = handcamera::SampleRows(gpu, out, patch, q, eyes, colour.use, p, sheet);
    const size_t stride = 2 * res * res * 4, at = 4 * (res * res + res / 2 - 10) + 3;
    check(rows == 4 && sheet.size() == 4 * stride, "missing sample rows", 0);
    for (int i : {0, 2})
        check(sheet.at(i * stride + at) > 230 && sheet.at((i+1) * stride + at) == 0, "reference and mask", 0);
    // The hand and desk are equally bright in IR. Give the hand either
    // colour, then neither. A dark watch beside it must survive the key.
    handcamera::Cam lens;
    lens.colour = true;
    lens.usable = w / 2;
    Camera &cal = lens.cal;
    cal.width = w, cal.height = h;
    cal.fx = cal.fy = 600, cal.cx = w / 2, cal.cy = h / 2;
    cal.R[0][0] = 1, cal.R[1][1] = cal.R[2][2] = -1;
    handcut::Mat head{};
    for (int i = 0; i < 3; ++i) head.m[i][i] = 1;
    handcut::Hand hand{};
    hand.p[0][1] = -.05f, hand.p[0][2] = -.25f;
    for (int j = 1; j <= 20; ++j) {
        hand.p[j][0] = ((j - 1) / 4 - 2) * .003f;
        hand.p[j][1] = ((j - 1) % 4 - 1) * .009f;
        hand.p[j][2] = -.25f;
    }
    std::fill(frame.begin(), frame.end(), 158);
    gpu.Upload(grey.use[0].tex, w, 0, h, frame.data());
    auto &cam = colour.use[0];
    const int y0 = h / 4, y1 = 3 * h / 4, lines = y1 - y0;
    for (int shift : {-24, 24, 0}) {
        std::vector<uint8_t> nv(w * lines * 3 / 2, 128);
        for (int y = 0; y < lines; ++y)
            std::fill_n(nv.data() + y * w + w / 2 - 48, 16, 24);
        for (int y = lines / 2 - 42; y < lines / 2 + 66; y += 2)
            for (int x = w / 2 - 24; x < w / 2 + 24; x += 2)
                nv[(lines + y / 2) * w + x] += shift;
        cam.edge = handcamera::ColourEdge(lens, head, hand, nv, y0, y1);
        gpu.Upload(cam.tex, w, y0, y1, nv.data());
        gpu.Upload2(cam.tex2, w / 2, y0 / 2, y1 / 2, nv.data() + w * lines);
        gpu.DrawCamera(out, patch, q, eyes, colour.use, p, q);
        gpu.Read(out, pixels);
        for (int e : {0, 1}) {
            check(alpha(e, 0) > 245, "foreground lost", e);
            check(alpha(e, -34) > 245, "dark watch lost", e);
            check(shift ? alpha(e, 34) < 20 : alpha(e, 34) > 245, "desk or ambiguous colour", e);
        }
    }
    // The panel ends at x=0, at hand depth. Allow a few millimetres
    // of overlap to hide motion at the seam, never a whole extra finger.
    const std::vector<float> halfPanel = {
        -.1f,-.1f,-.25f, 0,-.1f,-.25f, 0,.1f,-.25f,
        -.1f,-.1f,-.25f, 0,.1f,-.25f, -.1f,.1f,-.25f};
    gpu.DrawCamera(out, patch, q, eyes, grey.use, p, q, &halfPanel);
    gpu.Read(out, pixels);
    for (int e : {0, 1}) {
        check(alpha(e, -10) > 245 && alpha(e, 3) > 235, "gap at panel edge", e);
        check(alpha(e, 22) < 10, "hand doubled beyond panel", e);
    }
    // A camera ahead of each eye makes the hand appear nearer in Room
    // View. Its centre moves in opposite directions on the two halves.
    // The panel boundary must stay put through the projection change.
    std::vector<handcamera::Cam> pair(2, lens);
    for (int e : {0, 1}) {
        pair[e].ring = e;
        pair[e].name = e ? "passthrough_right" : "passthrough_left";
        pair[e].cal.origin = V3{eyes[e][0], 0, -.057};
    }
    handmesh::Reprojection view;
    if (!handcamera::RoomProjection(pair, head, eyes, view)) return 1;
    gpu.DrawCamera(out, patch, q, eyes, grey.use, p, q, &halfPanel, &view);
    gpu.Read(out, pixels);
    for (int e : {0, 1})
        check(alpha(e, 3) > 235 && alpha(e, 22) < 10, "panel moved with hand", e);
    for (int y = 0; y < h; ++y) std::fill_n(frame.data() + y * w, w / 2, 20);
    gpu.Upload(grey.use[0].tex, w, 0, h, frame.data());
    for (const auto *source : {&grey, &colour}) {
        gpu.DrawCamera(out, patch, q, eyes, source->use, p, q, nullptr, &view);
        gpu.Read(out, pixels);
        for (int e : {0, 1}) {
            const int edge = e ? -17 : 17;
            check(alpha(e, edge - 3) < 32 && alpha(e, edge + 3) > 220, "wrong Room View disparity", e);
        }
    }
    // A foreground stripe 40 mm across, shifted right by 2 mm relative
    // to the tracked surface. Try brighter, darker and identical backgrounds.
    // Give each eye the same coaxial test camera to isolate segmentation.
    q.distance = .30;
    q.pose.m[2][3] = -.30f;
    const double centre[2][3] = {};
    handmesh::Mesh strip;
    for (float y : {-.04f, .04f})
        for (float x : {-.02f, .02f})
            strip.v.push_back({{x, y, -.30f}, {x < 0 ? -1.f : 1.f, 0, 0}, 0});
    strip.idx = patch.idx;
    std::vector<uint8_t> neutral(w * h / 2, 128);
    gpu.Upload2(cam.tex2, w / 2, 0, h / 2, neutral.data());
    cam.edge = {};
    for (int background : {225, 20, 158}) {
        std::fill(frame.begin(), frame.end(), uint8_t(background));
        for (int y = 0; y < h; ++y)
            std::fill_n(frame.data() + y * w + w / 2 - 36, 80, 158);
        gpu.Upload(grey.use[0].tex, w, 0, h, frame.data());
        gpu.Upload(cam.tex, w, 0, h, frame.data());
        for (const auto *src : {&grey, &colour}) {
            handcamera::Params look;
            for (bool trace : {false, true}) {
                look.trace = trace;
                gpu.DrawCamera(out, strip, q, centre, src->use, look, q);
                gpu.Read(out, pixels);
                for (int e : {0, 1}) {
                    const bool follows = trace && background != 158;
                    check((follows || background == 20) ? alpha(e, -39) < 70 : alpha(e, -39) > 135, "trim shifted edge", e);
                    check(follows ? alpha(e, 41) > 160 : alpha(e, 41) < 115, "recover shifted edge", e);
                    check(alpha(e, -30) > 245 && alpha(e, 47) < 30, "stripe interior and exterior", e);
                }
            }
        }
    }
    gpu.DrawCamera(out, patch, q, eyes, grey.use, {}, q, &halfPanel);
    gpu.Read(out, pixels);
    for (int e : {0, 1})
        check(alpha(e, -10) > 245 && alpha(e, 28) < 10, "trace crossed panel edge", e);
    // A completely discarded interior texel has no colour left. Restore
    // it from the ring without crossing the open slit alongside it.
    std::fill(frame.begin(), frame.end(), 158);
    for (int y = 0; y < h; ++y) std::fill_n(frame.data() + y*w + w/2 - 16, 3, 5);
    for (int y = h/2; y <= h/2+1; ++y)
        std::fill_n(frame.data() + y*w + w/2, 2, 5);
    gpu.Upload(grey.use[0].tex, w, 0, h, frame.data());
    gpu.Upload(cam.tex, w, 0, h, frame.data());
    handcamera::Params pinhole;
    pinhole.solid = -1;
    pinhole.keySpread = 0;
    for (const auto *src : {&grey, &colour}) {
        for (bool trace : {false, true}) {
            pinhole.trace = trace;
            gpu.DrawCamera(out, strip, q, centre, src->use, pinhole, q);
            gpu.Read(out, pixels);
            for (int e : {0, 1}) {
                check(trace ? alpha(e, 0) > 220 : alpha(e, 0) < 64, "discarded hole", e);
                check(alpha(e, -15) < 32, "open slit filled", e);
                const auto red = pixels[4 * ((res / 2 * 2 + e) * res + res / 2)];
                if (trace) check(red > 120, "hole filled with black", e);
            }
        }
    }
    // A rolled wrist used to turn the thin axis of the old tube toward
    // both visible edges of the forearm. Render the same arm over black.
    std::fill(frame.begin(), frame.end(), 5);
    for (int y = h / 2 - 68; y <= h / 2 + 68; ++y)
        std::fill_n(frame.data() + y*w, w, 90);
    gpu.Upload(grey.use[0].tex, w, 0, h, frame.data());
    gpu.Upload(cam.tex, w, 0, h, frame.data());
    handcut::Hand rolled{};
    for (int j = 0; j < 21; ++j) {
        rolled.p[j][0] = j ? -.1415f : -.06f;
        rolled.p[j][2] = -.30f;
    }
    rolled.p[5][2] += .03f;
    rolled.p[17][2] -= .03f;
    rolled.hasElbow = true;
    rolled.elbow[0] = .10f;
    rolled.elbow[2] = -.30f;
    lens.colour = false;
    float light = 0;
    const auto arm = handcamera::ArmHull(rolled, head, {lens, frame, 0, h}, &light);
    check(std::abs(light * 255 - 90) < 1, "arm exposure lost", 0);
    const handcamera::Fit fit;
    handcamera::Params sleeve;
    sleeve.wrist[0] = .072f;
    sleeve.wrist[1] = .16f;
    for (bool fitted : {false, true}) {
        grey.use[0].armLight = colour.use[2].armLight = light;
        handmesh::Mesh surface;
        handmesh::Build(rolled, centre[0], surface, .16f, &fit.width, fitted ? &arm : nullptr);
        handmesh::RoundHulls(surface);
        for (const auto *src : {&grey, &colour}) {
            gpu.DrawCamera(out, surface, q, eyes, src->use, sleeve, q);
            gpu.Read(out, pixels);
            for (int e : {0, 1}) for (int sign : {-1, 1}) {
                auto atY = [&](int y) { return pixels[4 * (((res / 2 + y) * 2 + e) * res + res / 2) + 3]; };
                check(fitted ? atY(sign * 56) > 220 : atY(sign * 56) < 40, "forearm edge clipped", e);
                check(atY(sign * 80) < 10, "black room included", e);
            }
        }
    }
    // Three fingers close together. Only the middle one has moved in
    // the picture. The wider probes land on the neighbouring fingers.
    handmesh::Mesh fingers;
    for (float centreX : {-.019f, 0.f, .019f}) {
        const int first = int(fingers.v.size());
        for (float y : {-.04f, .04f})
            for (float x : {-.008f, .008f})
                fingers.v.push_back({{centreX + x, y, -.30f}, {x < 0 ? -1.f : 1.f, 0, 0}, 0});
        for (int i : patch.idx) fingers.idx.push_back(uint16_t(first + i));
    }
    std::fill(frame.begin(), frame.end(), 158);
    gpu.Upload(grey.use[0].tex, w, 0, h, frame.data());
    for (int background : {235, 25}) {
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const int dx = x - w / 2;
                const bool hand = std::abs(dx - 3) < 16 || std::abs(std::abs(dx) - 38) < 16;
                frame[y*w + x] = hand ? 130 : background;
            }
        gpu.Upload(cam.tex, w, 0, h, frame.data());
        gpu.DrawCamera(out, fingers, q, centre, colour.use, {}, q);
        gpu.Read(out, pixels);
        for (int e : {0, 1}) {
            auto red = [&](int x) { return pixels[4 * ((res / 2 * 2 + e) * res + res / 2 + x)]; };
            check(alpha(e, -15) < 105 && alpha(e, 16) > 150, "middle finger moved inside gap", e);
            check(alpha(e, -18) < 45 && alpha(e, 20) < 45 && alpha(e, 21) < 45, "adjacent finger bleed", e);
            check(alpha(e, -37) > 245 && alpha(e, 23) > 200 && alpha(e, 37) > 245, "other fingers moved", e);
            // Filtering samples both sides of the edge, even the clear texel.
            for (int x : {-14, -13, 21, 22})
                check(std::abs(red(x) - 130) < 25, "room colour in filtered edge", e);
        }
    }
    q.size = .43;
    q.distance = .40;
    q.pose.m[2][3] = -.40f;
    const double mm = 1000 * q.size / res;
    // A hard edge a quarter of the way down the quad. The last
    // covered texel must sample its own colour and opacity, even far
    // from the centre. No key, trace or feather to alter the result.
    {
        handmesh::Mesh block;
        for (float y : {float(q.size / 4), .15f})
            for (float x : {-.04f, .04f})
                block.v.push_back({{x, y, -.40f}, {0, 0, 1}, 0});
        block.idx = patch.idx;
        std::fill(frame.begin(), frame.end(), 158);
        gpu.Upload(cam.tex, w, 0, h, frame.data());
        handcamera::Params hard;
        hard.key = false;
        hard.grow = hard.soft = 0;
        gpu.DrawCamera(out, block, q, centre, colour.use, hard, q);
        gpu.Read(out, pixels);
        for (int e : {0, 1}) {
            const int last = 4 * (((res / 4 - 1) * 2 + e) * res + res / 2);
            check(pixels[last + 3] > 245 && pixels[last + 8 * res + 3] < 10, "off-centre alpha blurred", e);
            check(std::abs(pixels[last] - 158) < 3, "off-centre colour blurred", e);
        }
    }

    // A 4 mm gap between two 14 mm fingers above the centre of
    // the forearm square must stay open against a bright or dark desk.
    {
        handmesh::Mesh pair;
        for (float x : {-.009f, .009f})
            handmesh::AddCapsule({{x, .07f, -.40f}, {x, .13f, -.40f}, .007f, .007f}, pair);
        for (int background : {235, 20}) {
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    const int dx = std::abs(x - w / 2);
                    frame[y*w + x] = dx >= 3 && dx < 24 ? 158 : background;
                }
            gpu.Upload(cam.tex, w, 0, h, frame.data());
            gpu.Upload(grey.use[0].tex, w, 0, h, frame.data());
            gpu.DrawCamera(out, pair, q, eyes, colour.use, {}, q);
            gpu.Read(out, pixels);
            for (int e : {0, 1}) {
                const int row = (res / 2 - int(100 / mm)) * 2 + e;
                auto opacity = [&](int x) { return pixels[4 * (row * res + res / 2 + x) + 3]; };
                check(opacity(-1) < 45 && opacity(0) < 45, "off-centre finger gap filled", e);
                check(opacity(-11) > 245 && opacity(10) > 245, "off-centre finger cut away", e);
            }
        }
    }

    // A diagonal finger inside a typical hand-and-forearm square.
    // Sum coverage along each row to locate its boundary to a fraction
    // of a pixel. A staircase has large changes in this position error.
    for (float slope : {.14f, .37f, .72f}) {
        handmesh::Mesh slant;
        for (float y : {-.06f, .06f})
            for (float x : {-.008f, .008f})
                slant.v.push_back({{x - y * slope, y, -.40f}, {x < 0 ? -1.f : 1.f, 0, 0}, 0});
        slant.idx = patch.idx;
        for (int background : {235, 20}) {
            // 8 mm to either side at 40 cm is 12 camera pixels.
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    const double dx = std::abs(x - w / 2 - (y - h / 2) * slope);
                    const double cover = std::clamp(12.5 - dx, 0., 1.);
                    frame[y*w + x] = uint8_t(background + (158 - background) * cover + .5);
                }
            gpu.Upload(cam.tex, w, 0, h, frame.data());
            gpu.Upload(grey.use[0].tex, w, 0, h, frame.data());
            gpu.DrawCamera(out, slant, q, centre, colour.use, {}, q);
            gpu.Read(out, pixels);
            for (int e : {0, 1}) {
                double steps = 0, transition = 0, last = 0, bias = 0;
                const int n = int(38 / mm);
                for (int y = -n; y < n; ++y) {
                    const double mid = (y + .5) * slope;
                    const int begin = int(std::round(mid));
                    double right = begin;
                    for (int x = begin; x < begin + int(17 / mm); ++x) {
                        const double a = pixels[4 * (((res / 2 + y) * 2 + e) * res + res / 2 + x) + 3] / 255.;
                        right += a;
                        transition += 4 * a * (1 - a);
                    }
                    const double error = (right - mid) * mm - 8;
                    bias += error;
                    if (y != -n) steps += (error - last) * (error - last);
                    last = error;
                }
                check(std::sqrt(steps / (2*n - 1)) < .15, "stair steps on diagonal finger", e);
                check(transition * mm / (2*n) < .9, "blurred diagonal finger", e);
                check(std::abs(bias / (2*n)) < .45, "diagonal finger edge displaced", e);
            }
        }
    }

    // A stationary finger as the surrounding quad drifts by one texel.
    // Undo the grid motion before comparing successive right edges.
    handmesh::Mesh still;
    for (float y : {-.06f, .06f})
        for (float x : {-.008f, .008f})
            still.v.push_back({{x, y, -.40f}, {x < 0 ? -1.f : 1.f, 0, 0}, 0});
    still.idx = patch.idx;
    for (int background : {20, 158, 235}) {
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                double cover = std::clamp(12.5 - std::abs(x - w / 2), 0., 1.);
                frame[y*w + x] = uint8_t(background + (158 - background) * cover + .5);
            }
        gpu.Upload(cam.tex, w, 0, h, frame.data());
        gpu.Upload(grey.use[0].tex, w, 0, h, frame.data());
        double last[2] = {}, worst[2] = {};
        for (int i = 0; i <= 12; ++i) {
            double offset = i / 12.;
            q.pose.m[0][3] = float(offset * q.size / res);
            gpu.DrawCamera(out, still, q, centre, colour.use, {}, q);
            gpu.Read(out, pixels);
            for (int e : {0, 1}) {
                double edge = offset;
                for (int x = 0; x < 20; ++x) edge += alpha(e, x) / 255.;
                if (i) worst[e] = std::max(worst[e], std::abs(edge - last[e]));
                last[e] = edge;
            }
        }
        // Only the geometry distinguishes finger from desk at equal brightness.
        if (background == 158 && gpu.CoreSamples() == 1) continue;
        for (int e : {0, 1})
            check(worst[e] < (gpu.CoreSamples() == 4 ? .25 : .35), "stationary finger edge shimmer", e);
    }
    // The same finger on a dark desk, now with a forgiving margin. Both
    // camera paths should retain the requested extra strip and release it
    // immediately on return to the tight profile.
    q.pose.m[0][3] = 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) frame[y*w + x] = std::abs(x - w / 2) < 12 ? 158 : 20;
    gpu.Upload(cam.tex, w, 0, h, frame.data());
    gpu.Upload(grey.use[0].tex, w, 0, h, frame.data());
    for (const auto *camera : {&grey, &colour}) {
        handcamera::Params profile;
        profile.tight = false;
        for (float margin : {0.f, .003f, .005f, -1.f}) {
            if (margin < 0) profile.tight = true;
            else profile.margin = margin;
            gpu.DrawCamera(out, still, q, centre, camera->use, profile, q);
            gpu.Read(out, pixels);
            for (int e : {0, 1}) {
                double width = 0;
                for (int x = 0; x < 22; ++x) width += alpha(e, x) / 255.;
                check(std::abs(width * mm - (8 + 1000 * std::max(0.f, margin))) < 1,
                      "incorrect finger margin", e);
            }
        }
    }
    // Matched to Room View near the shared space's things: the hand shows where Room View shows it
    // (nearer than it is: lenses 57 mm ahead of the eyes put a hand at 40 cm at about 35 cm), and a
    // thing hides it by where it physically is. A box over the right half, its face between the two
    // depths, is in front of the real hand: it hides that half. Behind the real hand it hides nothing.
    // (Drawn at the shown depth, the hand was in front of the first box too.)
    {
        handsolids::Demo box;
        check(box.Make(), "no room for the box's mesh", 0);
        const double d = .40;
        handmesh::Mesh flat;
        for (float y : {-.03f, .03f})
            for (float x : {-.03f, .03f}) flat.v.push_back({{x, y, float(-d)}, {0, 0, 1}, 0});
        flat.idx = patch.idx;
        handmesh::Quad at{};
        at.pose.m[0][0] = at.pose.m[1][1] = at.pose.m[2][2] = 1;
        at.pose.m[2][3] = float(-d);
        at.distance = d;
        at.size = res * .0005;
        std::vector<handcamera::Cam> lenses(2, lens);
        for (int e : {0, 1}) {
            lenses[e].colour = true, lenses[e].ring = e;
            lenses[e].name = e ? "passthrough_right" : "passthrough_left";
            lenses[e].cal.origin = V3{eyes[e][0], 0, -.057};
        }
        handmesh::Reprojection room;
        check(handcamera::RoomProjection(lenses, head, eyes, room), "no Room View projection", 0);
        std::fill(frame.begin(), frame.end(), 158);
        gpu.Upload(grey.use[0].tex, w, 0, h, frame.data());
        handcamera::Params plain;
        plain.solid = -1;
        plain.soft = 0;
        // where the hand's left edge is in each eye: the same with things near it as without
        auto leftEdge = [&](int e) {
            int x = -res / 2 + 1;
            while (x < 0 && alpha(e, x) < 128) ++x;
            return x;
        };
        gpu.DrawCamera(out, flat, at, eyes, grey.use, plain, at, nullptr, &room);
        gpu.Read(out, pixels);
        const int alone[2] = {leftEdge(0), leftEdge(1)};
        for (int e : {0, 1}) check(alone[e] > -res / 2 + 1 && alone[e] < -30, "matched hand's edge not found", e);
        for (double face : {.375, .43}) {
            handsolids::Thing t;
            t.mesh = 1, t.count = 36, t.flags = handsolids::kSolid;
            t.world[0] = t.world[5] = .3f, t.world[10] = .1f;
            t.world[3] = .15f, t.world[11] = float(-face - .05);
            for (int k = 0; k < 3; ++k) t.mid[k] = t.world[k * 4 + 3];
            t.radius = .3f;
            handsolids::List things;
            const std::string msg = handsolids::Encode(1, {t});
            things.Take(msg.data(), msg.size(), 0);
            gpu.Among(&things, kSlackM, 0, box.dir);
            gpu.DrawCamera(out, flat, at, eyes, grey.use, plain, at, nullptr, &room);
            gpu.Read(out, pixels);
            const bool before = face < d;
            for (int e : {0, 1}) {
                check(alpha(e, -30) > 220, "matched hand missing beside the thing", e);
                check(leftEdge(e) == alone[e], "the hand changed size with a thing near it", e);
                check(before ? alpha(e, 30) < 32 : alpha(e, 30) > 220,
                      before ? "a thing in front of the real hand didn't hide it" : "a thing behind the real hand hid it", e);
            }
            gpu.Among(nullptr, kSlackM, 0, box.dir);
        }
    }
    gpu.FreeOutput(out);
    gpu.Done();
    return failed != 0;
}
