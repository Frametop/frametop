// A separate, user-started process. No readback, file writes or camera
// requests in the display loop. The same pose, square, textures and shader
// produce a wide reference and the current mask for each available mode.
#pragma once

#include "handcameraarm.h"
#include "handcamerafeed.h"
#include "handmesh.h"
#include "../conf/ft_pinlock.h"

#include <chrono>
#include <csignal>
#include <thread>

namespace handcamera {

constexpr float kReference = .018f;

template<class Gpu, class Output>
int SampleRows(Gpu &gpu, Output &out, const handmesh::Mesh &mesh, const handmesh::Quad &q, const double eyes[2][3],
               const Use use[kUses], Params look, std::vector<uint8_t> &sheet) {
    std::vector<uint8_t> pixels;
    sheet.clear();
    int count = 0;
    auto pair = [&](const Use *sources) {
        Params wide = look;
        wide.tight = true;
        wide.grow = std::max(kReference, Grow(look));
        wide.soft = 0;
        wide.key = false;
        for (auto &p : {wide, look}) {
            gpu.DrawCamera(out, mesh, q, eyes, sources, p, q);
            gpu.Read(out, pixels);
            sheet.insert(sheet.end(), pixels.begin(), pixels.end());
            ++count;
        }
    };
    pair(use);
    if (use[0].colour && use[2].ok) {
        const Use grey[kUses] = {use[2], use[3], {}, {}};
        pair(grey);
    }
    return count;
}

// Copy both sides from the short camera ring before drawing or encoding
// either PNG. They share textures, so replay the uploads one hand at a time.
struct SampleUploads {
    struct Plane {
        unsigned tex;
        int w, y0, y1;
        bool pairs;
        std::vector<uint8_t> bytes;
    };
    std::vector<Plane> planes;
    void Upload(unsigned tex, int w, int y0, int y1, const uint8_t *src) {
        planes.push_back({tex, w, y0, y1, false, {src, src + size_t(y1 - y0) * w}});
    }
    void Upload2(unsigned tex, int w, int y0, int y1, const uint8_t *src) {
        planes.push_back({tex, w, y0, y1, true, {src, src + size_t(y1 - y0) * w * 2}});
    }
    template<class Gpu> void Send(Gpu &gpu) const {
        for (const Plane &p : planes) {
            if (p.pairs) gpu.Upload2(p.tex, p.w, p.y0, p.y1, p.bytes.data());
            else gpu.Upload(p.tex, p.w, p.y0, p.y1, p.bytes.data());
        }
    }
};

// The pictures cover only the hands and a narrow strip around them. Set
// up the eyes at capture time, without starting a second SteamVR overlay.
template<class Gpu, class Output, class Clock, class Writer>
int RecordFit(Params settings, Clock now, Writer png, const volatile sig_atomic_t &stop) {
    if (!ft_pin_allowed()) return 1;
    const std::string game = RunDir() + "/in-game";
    const auto root = std::filesystem::path(FitPath()).parent_path();
    std::error_code ec;
    std::filesystem::create_directories(root, ec);
    std::string dir = (root / "sample-XXXXXX").string();
    if (ec || !mkdtemp(dir.data())) return 1;
    std::ofstream index(dir + "/index.jsonl");
    Gpu gpu;
    Output out;
    if (!index || !gpu.Init({}, kCameraEyePx) || !gpu.MakeOutput(out, false)) return 1;
    const auto fit = ReadFit(FitPath());
    Feed feed;
    feed.params = settings;
    feed.params.tight = true;
    feed.params.grow = std::max(kReference, Grow(settings));   // copy enough rows for the wide picture too
    handcut::Hands hands;
    Mat identity{};
    for (int i = 0; i < 3; ++i) identity.m[i][i] = 1;
    std::vector<uint8_t> sheet;
    handmesh::Mesh mesh;
    int saved = 0;
    int64_t last = 0;
    const int64_t start = now();
    for (int tick = 0; !stop && tick < 32; ++tick) {
        int64_t wait = start + tick * 250000000LL - now();
        if (wait > 0) std::this_thread::sleep_for(std::chrono::nanoseconds(wait));
        const int64_t t = now();
        if (stop || t - start >= 8000000000LL || !ft_pin_allowed() || !access(game.c_str(), F_OK)) break;
        if (!hands.Update(identity, t) || hands.captureNs() <= last || !feed.Ready(gpu, t)) continue;
        last = hands.captureNs();
        const Mat &head = hands.captureHead();
        double pos[3], eyes[2][3];
        for (int i = 0; i < 3; ++i) {
            pos[i] = head.m[i][3];
            for (int e : {0, 1}) eyes[e][i] = pos[i] + head.m[i][0] * (e ? .032 : -.032);
        }
        timespec raw;
        clock_gettime(CLOCK_MONOTONIC_RAW, &raw);
        const int64_t offset = raw.tv_sec * 1000000000LL + raw.tv_nsec - now();
        struct Side {
            Params look;
            handcut::Hand surface;
            Use use[kUses];
            SampleUploads uploads;
            handcut::Hull arm;
            bool ready = false;
        } sides[2];
        for (const auto &h : hands.seen()) {
            Side &side = sides[h.right];
            side.look = settings;
            side.surface = WithArm(h, head, side.look);
            side.ready = feed.Take(side.uploads, h.right, side.surface, head, last, offset, side.use);
            if (side.ready) side.arm = feed.Arm(side.surface, head, side.use);
        }
        for (const auto &h : hands.seen()) {
            auto &[look, surface, use, uploads, arm, ready] = sides[h.right];
            if (!ready || stop || !ft_pin_allowed()) continue;
            uploads.Send(gpu);
            const auto &width = fit[h.right].width;
            handmesh::Build(surface, pos, mesh, surface.hasElbow ? look.wrist[1] : 0, &width, &arm);
            handmesh::RoundHulls(mesh);
            handmesh::Quad q;
            if (!handmesh::Place(mesh, eyes, .04, q, feed.params.grow)) continue;
            int rows = SampleRows(gpu, out, mesh, q, eyes, use, look, sheet);
            if (stop || !ft_pin_allowed()) break;
            std::string name = std::to_string(last) + (h.right ? "-R.png" : "-L.png");
            if (!png((dir + "/" + name).c_str(), kCameraEyePx * 2, kCameraEyePx * rows, 4, sheet.data(), kCameraEyePx * 8))
                return 1;
            Json::Value info;
            info["file"] = name;
            info["seconds"] = (t - start) / 1e9;
            info["colour"] = use[0].colour;
            info["ir"] = !use[0].colour || use[2].ok;
            for (const Use &u : use) {
                if (!u.ok) continue;
                Json::Value source;
                source["name"] = feed.cams[u.camera].name;
                if (u.colour) {
                    source["dequeue_delta_ms"] = u.dequeueDeltaNs / 1e6;
                    const auto &cal = feed.cams[u.camera].cal;
                    source["shift_px"].append(u.f[2] - float(cal.cx));
                    source["shift_px"].append(u.f[3] - float(cal.cy));
                }
                info["sources"].append(source);
            }
            info["size_m"] = q.size;
            info["trace"] = Trace(look) && (!use[0].colour || use[2].ok);
            info["tight"] = settings.tight;
            info["margin_m"] = settings.margin;
            info["grow_m"] = Grow(settings);
            info["soft_m"] = settings.soft;
            for (float f : width) info["width"].append(f);
            for (const auto &p : h.p)
                for (double x : RoomToHead(head, p)) info["joints_head_m"].append(x);
            if (surface.hasElbow)
                for (double x : RoomToHead(head, surface.elbow)) info["arm_end_m"].append(x);
            for (const auto &v : arm.v)
                for (double x : RoomToHead(head, v.data())) info["arm_hull_m"].append(x);
            Json::StreamWriterBuilder writer;
            writer["indentation"] = "";
            index << Json::writeString(writer, info) << std::endl;
            if (!index) return 1;
            ++saved;
        }
    }
    gpu.FreeOutput(out);
    gpu.Done();
    if (!saved) {
        index.close();
        unlink((dir + "/index.jsonl").c_str());
        rmdir(dir.c_str());
        return 1;
    }
    std::printf("%s\n", dir.c_str());
    return 0;
}

}  // namespace handcamera
