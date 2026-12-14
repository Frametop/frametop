// The shared space's things round a hand, from ft-space to ft-handview, so that the drawn hand and
// what's drawn round it hide each other as real ones would (space/DESIGN.md, "Hands and depth"):
// ft-handview draws a hand's picture over the space's, so where a thing is nearer the eyes than the
// hand it leaves the hand out, pixel by pixel, and the space's own picture of the thing shows.
//
// Two ways at once. A thing's mesh is written once, as a file in Dir() (`<session>-<mesh>`,
// EncodeMesh), the first time it's near a hand. Where things are is a datagram on @ft_handview as
// often as the hands are seen, and as they move: kWord, then a Head and its Things. It's good for
// kFreshNs: with ft-space gone, the hands are drawn as with nothing there. The Head says which
// planes the space's pictures stand in too, so that the hands are drawn in front of those (handfront.h):
// the sheet's in the Head, and any more (the detail window's) after the Things. With the sheet alone
// a list is as it was before there were more.
//
// It holds for any hand ft-handview draws. With Room View on a camera hand is drawn over the space
// and the panels (handbacking.h) and nowhere else, so a thing that only backs a hand (a window's
// glass: not kSolid) is in the list too.
//
// No GPU or SteamVR calls (screens/tests/handsolids-test.cpp).
#pragma once

#include "handfront.h"

#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace handsolids {

constexpr char kWord[8] = "solids ";    // 8 bytes, its end included
constexpr uint32_t kMost = 160;         // things in a list
constexpr uint32_t kMostPlanes = 3;     // the space's pictures' planes in a list
constexpr int64_t kFreshNs = 500'000'000;
constexpr size_t kMostVertices = 60000, kMostIndices = 180000;   // in a mesh's file
constexpr char kMeshMagic[8] = {'F', 'T', 'S', 'O', 'L', 'I', 'D', '1'};

enum Flags : uint32_t {
    kSolid = 1,   // it hides a hand it's in front of
    kCut = 2,     // only what's between `lo` and `hi`, in its scene's space, is there
    kStops = 4,   // a drawn hand stops at it (handpose.h): drawn one-sided, so what's behind its
                  // triangles is inside it, and its app lets hands stop there (FT_HANDS_STOP)
};

struct Head {
    uint64_t session = 0;   // ft-space's: its meshes' numbers are its own
    uint32_t count = 0, size = 0;   // things, and the bytes each takes
    uint32_t planes = 0, spare = 0;   // how many: `sheet` is the first, the rest follow the Things
    handfront::Plane sheet;
};

struct Thing {
    uint32_t mesh = 0, first = 0, count = 0, flags = 0;   // which of its mesh's indices
    float world[12] = {};    // its own space -> the room (the standing universe), 3x4 by rows
    float scene[12] = {};    // the room -> its scene's space (kCut)
    float lo[3] = {}, hi[3] = {};
    float mid[3] = {}, radius = 0;   // a ball round it, in the room
};

constexpr size_t kMaxBytes = sizeof kWord + sizeof(Head) + kMost * sizeof(Thing) + (kMostPlanes - 1) * sizeof(handfront::Plane);

// Where the meshes' files are: by the user's number, as ft-hands' are (fh::RuntimeDir), since a
// Frametop terminal's XDG_RUNTIME_DIR is its own.
inline std::string Dir() { return "/run/user/" + std::to_string(getuid()) + "/frametop-space"; }
inline std::string MeshName(uint64_t session, uint32_t mesh) { return std::to_string(session) + "-" + std::to_string(mesh); }

inline std::string Encode(uint64_t session, const std::vector<Thing> &list, const std::vector<handfront::Plane> &planes) {
    Head h;
    h.session = session, h.count = uint32_t(list.size() < kMost ? list.size() : kMost), h.size = sizeof(Thing);
    h.planes = uint32_t(std::min<size_t>(planes.size(), kMostPlanes));
    if (h.planes) h.sheet = planes[0];
    const size_t things = sizeof kWord + sizeof h + h.count * sizeof(Thing), more = h.planes > 1 ? h.planes - 1 : 0;
    std::string out(things + more * sizeof(handfront::Plane), 0);
    std::memcpy(&out[0], kWord, sizeof kWord);
    std::memcpy(&out[sizeof kWord], &h, sizeof h);
    if (h.count) std::memcpy(&out[sizeof kWord + sizeof h], list.data(), h.count * sizeof(Thing));
    if (more) std::memcpy(&out[things], &planes[1], more * sizeof(handfront::Plane));
    return out;
}
inline std::string Encode(uint64_t session, const std::vector<Thing> &list, const handfront::Plane *sheet = nullptr) {
    return Encode(session, list, sheet ? std::vector<handfront::Plane>{*sheet} : std::vector<handfront::Plane>{});
}

inline bool Is(const char *msg, size_t n) { return n >= sizeof kWord && std::memcmp(msg, kWord, sizeof kWord) == 0; }

// False for anything but a whole list of sound numbers (what's given is left as it was).
inline bool Decode(const char *msg, size_t n, Head *head, std::vector<Thing> *out, std::vector<handfront::Plane> *planes = nullptr) {
    Head h;
    if (!Is(msg, n) || n < sizeof kWord + sizeof h) return false;
    std::memcpy(&h, msg + sizeof kWord, sizeof h);
    const size_t things = sizeof kWord + sizeof h + size_t(h.count) * sizeof(Thing), more = h.planes > 1 ? h.planes - 1 : 0;
    if (h.size != sizeof(Thing) || h.count > kMost || h.planes > kMostPlanes || n != things + more * sizeof(handfront::Plane)) return false;
    std::vector<Thing> list(h.count);
    if (h.count) std::memcpy(list.data(), msg + sizeof kWord + sizeof h, h.count * sizeof(Thing));
    std::vector<handfront::Plane> stood;
    if (h.planes) stood.push_back(h.sheet);
    stood.resize(h.planes);
    if (more) std::memcpy(&stood[1], msg + things, more * sizeof(handfront::Plane));
    auto sound = [](const float *v, int count) {
        for (int i = 0; i < count; ++i)
            if (!(std::fabs(v[i]) < 1e31f)) return false;
        return true;
    };
    for (const handfront::Plane &p : stood)
        if (!sound(p.at, 3) || !sound(p.out, 3)) return false;
    for (const Thing &t : list)
        if (!t.mesh || t.count % 3 || !sound(t.world, 12) || !sound(t.scene, 12) || !sound(t.lo, 3) || !sound(t.hi, 3) || !sound(t.mid, 3) ||
            !sound(&t.radius, 1) || t.radius < 0)
            return false;
    *head = h;
    out->swap(list);
    if (planes) planes->swap(stood);
    return true;
}

// A mesh's shape: places, and triangles of them.
struct Mesh {
    std::vector<float> pos;        // x, y, z a vertex
    std::vector<uint32_t> idx;
};

inline std::string EncodeMesh(const Mesh &m) {
    const uint32_t n[2] = {uint32_t(m.pos.size() / 3), uint32_t(m.idx.size())};
    std::string out(sizeof kMeshMagic + sizeof n, 0);
    std::memcpy(&out[0], kMeshMagic, sizeof kMeshMagic);
    std::memcpy(&out[sizeof kMeshMagic], n, sizeof n);
    out.append(reinterpret_cast<const char *>(m.pos.data()), size_t(n[0]) * 12);
    out.append(reinterpret_cast<const char *>(m.idx.data()), size_t(n[1]) * 4);
    return out;
}

// False for anything but a whole mesh whose triangles are of its own vertices.
inline bool DecodeMesh(const std::string &file, Mesh *out) {
    uint32_t n[2];
    const size_t head = sizeof kMeshMagic + sizeof n;
    if (file.size() < head || std::memcmp(file.data(), kMeshMagic, sizeof kMeshMagic) != 0) return false;
    std::memcpy(n, file.data() + sizeof kMeshMagic, sizeof n);
    if (n[0] > kMostVertices || n[1] > kMostIndices || n[1] % 3 || file.size() != head + size_t(n[0]) * 12 + size_t(n[1]) * 4) return false;
    Mesh m;
    m.pos.resize(size_t(n[0]) * 3), m.idx.resize(n[1]);
    if (n[0]) std::memcpy(m.pos.data(), file.data() + head, size_t(n[0]) * 12);
    if (n[1]) std::memcpy(m.idx.data(), file.data() + head + size_t(n[0]) * 12, size_t(n[1]) * 4);
    for (uint32_t i : m.idx)
        if (i >= n[0]) return false;
    for (float v : m.pos)
        if (!std::isfinite(v)) return false;
    *out = std::move(m);
    return true;
}

// ft-handview's side: the last list, while it's fresh.
class List {
public:
    bool Take(const char *msg, size_t n, int64_t nowNs) {
        Head h;
        std::vector<handfront::Plane> now;
        if (!Decode(msg, n, &h, &things_, &now)) return false;
        session_ = h.session, atNs_ = nowNs;
        // where a picture stood stays a moment: the picture that's up may still be there
        const auto same = [](const handfront::Plane &a, const handfront::Plane &b) { return std::memcmp(&a, &b, sizeof a) == 0; };
        bool moved = false;
        for (Stood &s : planes_)
            if (s.tillNs == INT64_MAX && std::none_of(now.begin(), now.end(), [&](const handfront::Plane &p) { return same(p, s.plane); }))
                s.tillNs = nowNs + kBothNs, moved = true;
        for (const handfront::Plane &p : now)
            if (std::none_of(planes_.begin(), planes_.end(), [&](const Stood &s) { return s.tillNs == INT64_MAX && same(s.plane, p); }))
                planes_.push_back({p, INT64_MAX}), moved = true;
        if (moved) ++stands_;
        return true;
    }
    bool fresh(int64_t nowNs) const { return nowNs - atNs_ <= kFreshNs; }
    uint64_t session() const { return session_; }
    const std::vector<Thing> &things() const { return things_; }
    // The planes the space's pictures are in: where they stand, and where they last did.
    const std::vector<handfront::Plane> &planes(int64_t nowNs) {
        planes_.erase(std::remove_if(planes_.begin(), planes_.end(), [&](const Stood &s) { return nowNs > s.tillNs; }), planes_.end());
        at_.clear();
        if (fresh(nowNs))
            for (const Stood &s : planes_) at_.push_back(s.plane);
        return at_;
    }
    int stands() const { return stands_; }   // changes as it's stood elsewhere

private:
    static constexpr int64_t kBothNs = 120'000'000;
    struct Stood {
        handfront::Plane plane;
        int64_t tillNs;
    };

    uint64_t session_ = 0;
    std::vector<Thing> things_;
    std::vector<Stood> planes_;
    std::vector<handfront::Plane> at_;
    int stands_ = 0;
    int64_t atNs_ = INT64_MIN / 2;
};

}  // namespace handsolids
