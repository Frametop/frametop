// How a drawn hand is to bend so it stops at the shared space's things instead of going into them
// (FrameSpace's DESIGN.md, "Hands and depth"): from ft-space to whoever draws the hands (Frametop's ft-handview),
// as a datagram on @ft_handview, kWord then a Head and its Hands, with each list of things told
// (handsolids.h). The hand that's tracked is still what touches, pinches and holds: only its picture
// bends, a finger resting on a block, a palm on a table, a fist round a rod's grip.
//
// Each joint's move is in the palm's own frame (Frame), so the drawer lays it on its own pose, its
// newest, which may be a frame or two on from the one ft-space bent: the move goes with the hand.
// A list is good for kFreshNs; with none fresh, a hand is drawn as tracked.
//
// No GPU or SteamVR calls (screens/tests/handbend-test.cpp; FrameSpace tests its solver in its own
// repository).
#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace handpose {

constexpr char kWord[8] = "hpose  ";   // 8 bytes, its end included
constexpr int64_t kFreshNs = 150'000'000;
constexpr float kMostM = 0.06f;        // the furthest a joint is moved

struct Head {
    uint64_t session = 0;   // ft-space's
    int64_t ns = 0;         // CLOCK_MONOTONIC: the moment of the pose it was worked out for
    uint32_t count = 0, size = 0;   // hands, and the bytes each takes
};

struct Hand {
    uint32_t right = 0;     // which hand
    uint32_t contacts = 0;  // joints that met something (0: drawn as tracked)
    float d[21][3] = {};    // each joint's move (MediaPipe's order), in the palm's frame, metres
};

// The palm's frame, rows x y z: y from the wrist toward the knuckles, z out of the palm's back for a
// right hand (into it for a left), x across. False for a hand too squashed to have one.
inline bool Frame(const float p[21][3], double r[3][3]) {
    double a[3], b[3], y[3], z[3];
    for (int i = 0; i < 3; ++i) a[i] = p[5][i] - p[0][i], b[i] = p[17][i] - p[0][i], y[i] = a[i] + b[i];
    z[0] = a[1] * b[2] - a[2] * b[1], z[1] = a[2] * b[0] - a[0] * b[2], z[2] = a[0] * b[1] - a[1] * b[0];
    const double ly = std::sqrt(y[0] * y[0] + y[1] * y[1] + y[2] * y[2]), lz = std::sqrt(z[0] * z[0] + z[1] * z[1] + z[2] * z[2]);
    if (!(ly > 1e-4) || !(lz > 1e-8)) return false;
    for (int i = 0; i < 3; ++i) r[1][i] = y[i] / ly, r[2][i] = z[i] / lz;
    // (made square to y, so it's a turn)
    const double k = r[2][0] * r[1][0] + r[2][1] * r[1][1] + r[2][2] * r[1][2];
    for (int i = 0; i < 3; ++i) r[2][i] -= k * r[1][i];
    const double l = std::sqrt(r[2][0] * r[2][0] + r[2][1] * r[2][1] + r[2][2] * r[2][2]);
    if (!(l > 1e-6)) return false;
    for (int i = 0; i < 3; ++i) r[2][i] /= l;
    r[0][0] = r[1][1] * r[2][2] - r[1][2] * r[2][1], r[0][1] = r[1][2] * r[2][0] - r[1][0] * r[2][2], r[0][2] = r[1][0] * r[2][1] - r[1][1] * r[2][0];
    return true;
}

// The moves from `p` to `bent`, in p's palm frame. False with no frame.
inline bool Moves(const float p[21][3], const float bent[21][3], Hand &out) {
    double r[3][3];
    if (!Frame(p, r)) return false;
    for (int j = 0; j < 21; ++j)
        for (int a = 0; a < 3; ++a) {
            double s = 0;
            for (int i = 0; i < 3; ++i) s += r[a][i] * (double(bent[j][i]) - p[j][i]);
            out.d[j][a] = float(s);
        }
    return true;
}

// Lays `k` of the moves `d` on `p`, in its own palm frame. False with no frame (p's left as it was).
inline bool Bend(const float d[21][3], float k, float p[21][3]) {
    double r[3][3];
    if (!Frame(p, r)) return false;
    for (int j = 0; j < 21; ++j)
        for (int i = 0; i < 3; ++i) p[j][i] += float(k * (r[0][i] * d[j][0] + r[1][i] * d[j][1] + r[2][i] * d[j][2]));
    return true;
}

inline std::string Encode(uint64_t session, int64_t ns, const std::vector<Hand> &hands) {
    Head h;
    h.session = session, h.ns = ns, h.count = uint32_t(hands.size() < 2 ? hands.size() : 2), h.size = sizeof(Hand);
    std::string out(sizeof kWord + sizeof h + h.count * sizeof(Hand), 0);
    std::memcpy(&out[0], kWord, sizeof kWord);
    std::memcpy(&out[sizeof kWord], &h, sizeof h);
    if (h.count) std::memcpy(&out[sizeof kWord + sizeof h], hands.data(), h.count * sizeof(Hand));
    return out;
}

inline bool Is(const char *msg, size_t n) { return n >= sizeof kWord && std::memcmp(msg, kWord, sizeof kWord) == 0; }

// False for anything but a whole list of sound moves, at most one a side (what's given is left as it was).
inline bool Decode(const char *msg, size_t n, Head *head, std::vector<Hand> *out) {
    Head h;
    if (!Is(msg, n) || n < sizeof kWord + sizeof h) return false;
    std::memcpy(&h, msg + sizeof kWord, sizeof h);
    if (h.size != sizeof(Hand) || h.count > 2 || n != sizeof kWord + sizeof h + size_t(h.count) * sizeof(Hand)) return false;
    std::vector<Hand> list(h.count);
    if (h.count) std::memcpy(list.data(), msg + sizeof kWord + sizeof h, h.count * sizeof(Hand));
    bool sides[2] = {false, false};
    for (const Hand &hand : list) {
        if (hand.right > 1 || sides[hand.right] || hand.contacts > 21) return false;
        sides[hand.right] = true;
        for (const auto &j : hand.d)
            for (const float v : j)
                if (!(std::fabs(v) <= kMostM)) return false;
    }
    *head = h;
    out->swap(list);
    return true;
}

}  // namespace handpose
