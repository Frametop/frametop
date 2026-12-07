// The Hands page's pose guide (user, 2026-12-07: "set a hand pose offset in settings that renders an
// example in game front left, right, top, bottom back arrows"). While Frametop Settings shows it
// ($XDG_RUNTIME_DIR/frametop-hands/pose-guide, at most kStale old: Settings touches it while it's on),
// each hand controller (the ft_pointer driver's ft_hand_left and ft_hand_right) carries labelled
// arrows along its aim: front, back, left and right on a card level with the aim, top and bottom on an
// upright one. The driver holds the hands as a game's controllers while it's up, trimmed by
// HANDS_GAME_TILT, _TURN and _ROLL (pointer/driver/hands/heldpose.h), so the arrows are where a game
// thinks the hand points: line left and right up with the palm's width. Their centre is the controller's
// grip, where a game holds its hand or gun: the middle finger's first knuckle, as the trim moves it.
//
// Plain overlays with pictures drawn here once, so no rendering of our own beside a game
// (ft-handview's hung the GPU in one: 2026-12-06).
#pragma once

#include <openvr.h>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace poseguide {

constexpr int kSize = 256;          // each card's picture, pixels
constexpr float kWidth = 0.16f;     // each card's width, m
constexpr double kStale = 15 * 60;  // a flag file older than this is left over: no guide (s)

// A picture to draw arrows and words on (RGBA, row 0 at the top).
struct Canvas {
    std::vector<uint8_t> px = std::vector<uint8_t>(kSize * kSize * 4, 0);
    void Dot(int x, int y, const uint8_t c[4]) {
        if (x < 0 || y < 0 || x >= kSize || y >= kSize) return;
        std::memcpy(&px[(y * kSize + x) * 4], c, 4);
    }
    void Disc(double cx, double cy, double r, const uint8_t c[4]) {
        for (int y = int(cy - r); y <= int(cy + r) + 1; ++y)
            for (int x = int(cx - r); x <= int(cx + r) + 1; ++x)
                if ((x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r) Dot(x, y, c);
    }
    void Line(double x0, double y0, double x1, double y1, double r, const uint8_t c[4]) {
        const int n = int(std::hypot(x1 - x0, y1 - y0)) + 1;
        for (int i = 0; i <= n; ++i) Disc(x0 + (x1 - x0) * i / n, y0 + (y1 - y0) * i / n, r, c);
    }
    // An arrow from the middle to (x, y), its head a triangle there.
    void Arrow(double x, double y, const uint8_t c[4]) {
        const double cx = kSize / 2.0, cy = kSize / 2.0, len = std::hypot(x - cx, y - cy);
        const double ux = (x - cx) / len, uy = (y - cy) / len, head = 26, half = 15;
        Line(cx, cy, x - ux * head, y - uy * head, 5, c);
        const double bx = x - ux * head, by = y - uy * head;
        const double ax[3] = {x, bx - uy * half, bx + uy * half}, ay[3] = {y, by + ux * half, by - ux * half};
        for (int py = 0; py < kSize; ++py)
            for (int pxl = 0; pxl < kSize; ++pxl) {
                int pos = 0, neg = 0;   // which side of each edge: inside is the same side of all three
                for (int k = 0; k < 3; ++k) {
                    const int j = (k + 1) % 3;
                    const double e = (ax[j] - ax[k]) * (py - ay[k]) - (ay[j] - ay[k]) * (pxl - ax[k]);
                    pos += e >= 0, neg += e <= 0;
                }
                if (pos == 3 || neg == 3) Dot(pxl, py, c);
            }
    }
    // Capital letters, 5 by 7, scaled; (x, y) the top left. Unknown letters are left out.
    void Text(int x, int y, const char *s, int scale, const uint8_t c[4]) {
        static const char *const glyphs[] = {
            "A.111.1...11...1111111...11...11...1", "B1111.1...11...11111.1...11...11111.",
            "C.111.1...11....1....1....1...1.111.", "E111111....1....1111.1....1....11111",
            "F111111....1....1111.1....1....1....", "G.111.1...11....1.1111...11...1.1111",
            "H1...11...11...1111111...11...11...1", "I.111...1....1....1....1....1...111.",
            "K1...11..1.1.1..11...1.1..1..1.1...1", "L1....1....1....1....1....1....11111",
            "M1...111.111.1.11.1.11...11...11...1", "N1...111..11.1.11..111...11...11...1",
            "O.111.1...11...11...11...11...1.111.", "P1111.1...11...11111.1....1....1....",
            "R1111.1...11...11111.1.1..1..1.1...1", "T11111..1....1....1....1....1....1..",
        };
        for (; *s; ++s, x += 6 * scale)
            for (const char *g : glyphs)
                if (g[0] == *s)
                    for (int r = 0; r < 7; ++r)
                        for (int k = 0; k < 5; ++k)
                            if (g[1 + r * 5 + k] == '1')
                                for (int dy = 0; dy < scale; ++dy)
                                    for (int dx = 0; dx < scale; ++dx) Dot(x + k * scale + dx, y + r * scale + dy, c);
    }
    // Words with a dark edge, to read against anything.
    void Label(int x, int y, const char *s, const uint8_t c[4]) {
        static const uint8_t edge[4] = {0, 0, 0, 220};
        for (int dy = -2; dy <= 2; dy += 2)
            for (int dx = -2; dx <= 2; dx += 2) Text(x + dx, y + dy, s, 3, edge);
        Text(x, y, s, 3, c);
    }
};

// The level card: front up the picture, right to its right.
inline Canvas LevelCard() {
    static const uint8_t front[4] = {80, 150, 255, 255}, back[4] = {50, 80, 150, 255};
    static const uint8_t right[4] = {255, 80, 70, 255}, left[4] = {150, 50, 45, 255};
    Canvas c;
    c.Arrow(128, 8, front), c.Arrow(128, 248, back), c.Arrow(8, 128, left), c.Arrow(248, 128, right);
    c.Label(140, 34, "FRONT", front), c.Label(140, 206, "BACK", back);
    c.Label(8, 92, "LEFT", left), c.Label(158, 92, "RIGHT", right);
    return c;
}

// The upright card: top up the picture.
inline Canvas UprightCard() {
    static const uint8_t top[4] = {90, 230, 110, 255}, bottom[4] = {50, 130, 60, 255};
    Canvas c;
    c.Arrow(128, 8, top), c.Arrow(128, 248, bottom);
    c.Label(140, 34, "TOP", top), c.Label(140, 206, "BOTTOM", bottom);
    return c;
}

// A card's place on a hand controller: turned as the Frame controller's tip (aim) pose (frame_controller_*.json,
// "tip": the driver's TipOffset), then by the card's own turn (columns: the card's x, y and normal), and centred
// on its OpenXR grip pose ("openxr_grip": the driver's GripOffset), which the driver puts on the hand.
inline vr::HmdMatrix34_t OnHand(const double cardX[3], const double cardY[3], const double cardZ[3]) {
    const double a = -40 * M_PI / 180, c = std::cos(a), s = std::sin(a);
    const double tip[3][3] = {{1, 0, 0}, {0, c, -s}, {0, s, c}};
    const double card[3][3] = {{cardX[0], cardY[0], cardZ[0]}, {cardX[1], cardY[1], cardZ[1]}, {cardX[2], cardY[2], cardZ[2]}};
    const double at[3] = {0.003117, -0.004277, 0.099501};
    vr::HmdMatrix34_t m{};
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) m.m[i][j] = float(tip[i][0] * card[0][j] + tip[i][1] * card[1][j] + tip[i][2] * card[2][j]);
        m.m[i][3] = float(at[i]);
    }
    return m;
}

class PoseGuide {
public:
    // Every frame: shows or hides the cards, from the flag file (twice a second) and the hand
    // controllers' device indices (once a second while it's up).
    void Tick(vr::IVROverlay *ov, vr::IVRSystem *sys) {
        const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        if (now - checkedAt_ < 0.5) return;
        checkedAt_ = now;
        const bool on = FlagUp();
        if (on && !made_) Make(ov);
        if (on && now - lookedAt_ >= 1.0) lookedAt_ = now, Look(sys);
        for (int r = 0; r < 2 && made_; ++r)
            for (int k = 0; k < 2; ++k) {
                if (on && device_[r] != vr::k_unTrackedDeviceIndexInvalid) {
                    const vr::HmdMatrix34_t m = Place(r, k);
                    ov->SetOverlayTransformTrackedDeviceRelative(h_[r][k], device_[r], &m);
                    ov->ShowOverlay(h_[r][k]);
                } else {
                    ov->HideOverlay(h_[r][k]);
                }
            }
        if (on != shown_) std::printf(on ? "pose guide: up\n" : "pose guide: down\n"), shown_ = on;
    }

private:
    static bool FlagUp() {
        const char *rt = std::getenv("XDG_RUNTIME_DIR");
        const std::string path = (rt && *rt ? std::string(rt) : "/run/user/" + std::to_string(getuid())) +
                                 "/frametop-hands/pose-guide";
        struct stat st;
        return stat(path.c_str(), &st) == 0 && std::difftime(std::time(nullptr), st.st_mtime) < kStale;
    }

    void Make(vr::IVROverlay *ov) {
        const Canvas level = LevelCard(), upright = UprightCard();
        for (int r = 0; r < 2; ++r)
            for (int k = 0; k < 2; ++k) {
                const std::string key = std::string("frametop.poseguide.") + (r ? "right" : "left") + (k ? ".upright" : ".level");
                if (ov->CreateOverlay(key.c_str(), "Frametop hand pose guide", &h_[r][k]) != vr::VROverlayError_None &&
                    ov->FindOverlay(key.c_str(), &h_[r][k]) != vr::VROverlayError_None)
                    return;
                const Canvas &c = k ? upright : level;
                ov->SetOverlayRaw(h_[r][k], const_cast<uint8_t *>(c.px.data()), kSize, kSize, 4);
                ov->SetOverlayWidthInMeters(h_[r][k], kWidth);
                ov->SetOverlaySortOrder(h_[r][k], 210);
                ov->SetOverlayInputMethod(h_[r][k], vr::VROverlayInputMethod_None);
            }
        made_ = true;
    }

    void Look(vr::IVRSystem *sys) {
        device_[0] = device_[1] = vr::k_unTrackedDeviceIndexInvalid;
        char serial[64];
        for (vr::TrackedDeviceIndex_t i = 1; i < vr::k_unMaxTrackedDeviceCount; ++i) {
            if (!sys->IsTrackedDeviceConnected(i)) continue;
            sys->GetStringTrackedDeviceProperty(i, vr::Prop_SerialNumber_String, serial, sizeof serial);
            if (!std::strcmp(serial, "ft_hand_left")) device_[0] = i;
            if (!std::strcmp(serial, "ft_hand_right")) device_[1] = i;
        }
    }

    // The level card lies in the aim's X-Z plane (front along -Z, facing +Y); the upright one in its
    // Y-Z plane, facing the other hand so its words read from between the hands.
    static vr::HmdMatrix34_t Place(int right, int upright) {
        if (!upright) {
            const double x[3] = {1, 0, 0}, y[3] = {0, 0, -1}, z[3] = {0, 1, 0};
            return OnHand(x, y, z);
        }
        const double s = right ? 1 : -1;
        const double x[3] = {0, 0, s}, y[3] = {0, 1, 0}, z[3] = {-s, 0, 0};
        return OnHand(x, y, z);
    }

    vr::VROverlayHandle_t h_[2][2] = {};
    vr::TrackedDeviceIndex_t device_[2] = {vr::k_unTrackedDeviceIndexInvalid, vr::k_unTrackedDeviceIndexInvalid};
    bool made_ = false, shown_ = false;
    double checkedAt_ = -1e9, lookedAt_ = -1e9;
};

}  // namespace poseguide
