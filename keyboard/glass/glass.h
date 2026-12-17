// The invisible overlay driven by ft-kbglass.cpp. The offline test supplies the overlay API.
#pragma once

#include <openvr.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <string_view>

namespace kbglass {
// Which pointers Full Keyboard can already read by itself (0.20.1, ScenePointer::calibrate).
// The Frametop hand controllers also advertise type "frame_controller", but their render
// models have no physical trigger. They need the same forwarding as the 3D mouse.
inline bool NativeController(int side, std::string_view model, bool ownsRole) {
    return ownsRole && model == (side ? "{frame_controller}frame_controller_right"
                                     : "{frame_controller}frame_controller_left");
}

// A dashboard transition changes the keyboard's source of input, even mid-press.
// Leave the dashboard's own hit target uncovered. Outside it, catch every laser so
// even a native controller's trigger can't also click the desktop behind the keys.
enum class Target { Hidden, Dashboard, Shield };
inline Target Route(bool shown, bool dashboard) {
    return !shown ? Target::Hidden : dashboard ? Target::Dashboard : Target::Shield;
}

constexpr float kLift = 0.002f;      // metres in front of the panel
constexpr float kHoldWide = 12.0f;   // times the panel's size while held
constexpr int kW = 512;              // the picture's width, and the mouse scale's
constexpr int64_t kSettleMs = 60;    // after a resize: points from before it are dropped
constexpr int64_t kKeepMs = 250;     // a still laser says where it is again this often (touch.py's IDLE, STUCK)
constexpr int64_t kKeepMaxMs = 30000; // ...a press for at most this long: its release was lost
constexpr float kMouseLaser = 0.3f;  // a laser starting nearer its point than this is the 3D mouse's

// Where a laser comes from, for a drag that carries the panel along it (keyboard/host/handle.py): a
// hand's laser from the hand, and the 3D mouse's from the eyes (the pointer helper starts its laser
// 0.15 m short of the cursor, so its own start is no pivot: screens' CarryRay takes the eyes too).
inline void LaserOrigin(const float device[3], const float head[3], const float hit[3], float out[3]) {
    const float dx = hit[0] - device[0], dy = hit[1] - device[1], dz = hit[2] - device[2];
    const float *from = dx * dx + dy * dy + dz * dz < kMouseLaser * kMouseLaser ? head : device;
    for (int k = 0; k < 3; ++k) out[k] = from[k];
}
// The device's and the head's positions in the standing universe, or false.
using Positions = std::function<bool(uint32_t device, float at[3], float head[3])>;

inline int64_t NowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

struct Panel {
    vr::HmdMatrix34_t pose{};
    float width = 0, height = 0;
    bool known() const { return width > 0 && height > 0; }
};

// One hand's laser on the glass.
struct Laser {
    bool on = false, pressed = false;
    uint32_t device = vr::k_unTrackedDeviceIndexInvalid;
    float u = 0, v = 0;
    int64_t saidMs = 0, pressMs = 0;
};

template <class Overlay>
class Glass {
public:
    Glass(Overlay *ov, vr::VROverlayHandle_t h, FILE *out = stdout, Positions positions = nullptr)
        : ov_(ov), h_(h), out_(out), positions_(std::move(positions)) {}

    bool shown() const { return shown_; }
    bool visible() const { return target_ == Target::Shield; }

    void Sync(bool dashboard) {
        const auto target = Route(shown_, dashboard);
        const bool changed = target != target_;
        if (changed) {
            target_ = target;
            if (!visible()) {
                ov_->HideOverlay(h_);
                held_ = false;
                for (int s = 0; s < 2; ++s) Leave(s);
                if (target == Target::Dashboard) std::fputs("dashboard\n", out_);
                return;
            }
        }
        // Held, it stays where the drag began: SteamVR finds a laser's point on the glass as it was
        // a moment ago, so a glass following the carried panel put each point off by the panel's
        // last move, and the carry shook (user, 2026-12-17: "super shaky and jittery as we move it").
        if (!visible() || held_ || !panel_.known()) return;
        // Hosted geometry comes at most ten times a second and omits curvature. Follow the
        // live overlay through a grip move, resize or bend, without changing the overlay itself.
        if (keyboard_ == vr::k_ulOverlayHandleInvalid) ov_->FindOverlay("org.framekeyboard.panel", &keyboard_);
        Panel p = panel_;
        float bend = 0;
        vr::ETrackingUniverseOrigin origin{};
        vr::HmdMatrix34_t pose{};
        float width = 0;
        if (keyboard_ != vr::k_ulOverlayHandleInvalid &&
            ov_->GetOverlayTransformAbsolute(keyboard_, &origin, &pose) == vr::VROverlayError_None &&
            origin == vr::TrackingUniverseStanding) {
            p.pose = pose;
            if (ov_->GetOverlayWidthInMeters(keyboard_, &width) == vr::VROverlayError_None && width > 0) {
                p.height *= width / p.width;
                p.width = width;
            }
            ov_->GetOverlayCurvature(keyboard_, &bend);
        } else {
            keyboard_ = vr::k_ulOverlayHandleInvalid;
        }
        if (changed || bend != bend_ || p.width != at_.width || p.height != at_.height ||
            std::memcmp(&p.pose, &at_.pose, sizeof p.pose))
            Place(p, bend);
    }

    void Command(const char *line) {
        Panel p;
        auto &m = p.pose.m;
        if (std::sscanf(line, "place %f %f %f %f %f %f %f %f %f %f %f %f %f %f", &m[0][0], &m[0][1], &m[0][2], &m[0][3],
                        &m[1][0], &m[1][1], &m[1][2], &m[1][3], &m[2][0], &m[2][1], &m[2][2], &m[2][3], &p.width,
                        &p.height) == 14) {
            panel_ = p;
        } else if (!std::strcmp(line, "show")) {
            shown_ = true;
        } else if (!std::strcmp(line, "hide")) {
            shown_ = false;
            Sync(false);
        } else if (!std::strcmp(line, "hold 1") || !std::strcmp(line, "hold 0")) {
            if (held_ == (line[5] == '1')) return;
            held_ = visible() && line[5] == '1';
            settleMs_ = NowMs() + kSettleMs;
            if (held_) Place(Wide(at_), 0);
        }
    }

    void Event(const vr::VREvent_t &ev, int side, bool native) {
        if (!visible()) return;
        Laser &l = lasers_[side];
        l.device = ev.trackedDeviceIndex;
        if (native) {
            // Never translate a native hover, press or release into a forwarded one.
            if (ev.eventType == vr::VREvent_MouseMove || ev.eventType == vr::VREvent_MouseButtonDown) {
                if (l.on) Leave(side);
                if (!physical_[side]) std::fputs("native\n", out_);
                physical_[side] = true;
            } else if (ev.eventType == vr::VREvent_FocusLeave) {
                physical_[side] = false;
            }
            return;
        }
        physical_[side] = false;
        switch (ev.eventType) {
            case vr::VREvent_MouseMove:
                if (NowMs() < settleMs_) return;
                l.on = true, Point(l, ev);
                Say(side, l.pressed ? "move" : "hover");
                break;
            case vr::VREvent_MouseButtonDown:
                if (ev.data.mouse.button != vr::VRMouseButton_Left || l.pressed) return;
                l.on = l.pressed = true, Point(l, ev);
                l.pressMs = NowMs();
                Say(side, "press");
                break;
            case vr::VREvent_MouseButtonUp:
                if (ev.data.mouse.button == vr::VRMouseButton_Left) Release(side);
                break;
            case vr::VREvent_FocusLeave:   // (a held press's release may go to another overlay now: it's over)
                Release(side);
                Leave(side);
                break;
            case vr::VREvent_ScrollSmooth:
            case vr::VREvent_ScrollDiscrete:
                std::fprintf(out_, "%s scroll %.3f %.3f\n", Name(side), ev.data.scroll.xdelta, ev.data.scroll.ydelta);
                break;
            default:
                break;
        }
    }

    // Lasers that rest where they are say so again.
    void Keep() {
        const int64_t now = NowMs();
        for (int s = 0; s < 2; ++s) {
            const Laser &l = lasers_[s];
            if (!l.on || now - l.saidMs < kKeepMs) continue;
            if (l.pressed && now - l.pressMs > kKeepMaxMs) continue;
            Say(s, l.pressed ? "move" : "hover");
        }
    }

private:
    Overlay *ov_;
    vr::VROverlayHandle_t h_;
    FILE *out_;
    Positions positions_;
    Panel panel_, at_;   // the keyboard's; where the glass is (wider than that while held)
    vr::VROverlayHandle_t keyboard_ = vr::k_ulOverlayHandleInvalid;
    Target target_ = Target::Hidden;
    bool shown_ = false, held_ = false, physical_[2]{};
    float bend_ = 0;
    int64_t settleMs_ = 0;
    int texH_ = 0;
    Laser lasers_[2];

    static const char *Name(int side) { return side ? "right" : "left"; }

    static Panel Wide(Panel p) {
        p.width *= kHoldWide, p.height *= kHoldWide;
        return p;
    }

    void Point(Laser &l, const vr::VREvent_t &ev) const {
        if (texH_ < 1) return;
        l.u = ev.data.mouse.x / kW, l.v = 1 - ev.data.mouse.y / float(texH_);   // (OpenVR's mouse origin is bottom left)
    }

    void Place(const Panel &p, float bend) {
        at_ = p;
        bend_ = bend;
        Texture();
        vr::HmdMatrix34_t t = at_.pose;
        for (int r = 0; r < 3; ++r) t.m[r][3] += t.m[r][2] * kLift;
        ov_->SetOverlayTransformAbsolute(h_, vr::TrackingUniverseStanding, &t);
        ov_->SetOverlayWidthInMeters(h_, at_.width);
        ov_->SetOverlayCurvature(h_, bend_);
        ov_->ShowOverlay(h_);
    }

    // Nothing to see, in the panel's shape: an overlay is as tall as its picture says.
    void Texture() {
        const int texH = int(kW * panel_.height / panel_.width + 0.5f);
        if (texH == texH_ || texH < 1 || texH > 4 * kW) return;
        texH_ = texH;
        std::string clear(size_t(kW) * size_t(texH) * 4, '\0');
        ov_->SetOverlayRaw(h_, clear.data(), kW, uint32_t(texH), 4);
        // (SteamVR's lasers hit the mouse scale's shape, not the picture's: docs/design.md)
        const vr::HmdVector2_t shape{{float(kW), float(texH)}};
        ov_->SetOverlayMouseScale(h_, &shape);
    }

    void Say(int side, const char *verb) {
        Laser &l = lasers_[side];
        l.saidMs = NowMs();
        const float x = (l.u - 0.5f) * at_.width, y = (0.5f - l.v) * at_.height;
        const auto &m = at_.pose.m;
        const float hit[3] = {m[0][3] + m[0][0] * x + m[0][1] * y, m[1][3] + m[1][0] * x + m[1][1] * y,
                              m[2][3] + m[2][0] * x + m[2][1] * y};
        std::fprintf(out_, "%s %s %.4f %.4f %.4f", Name(side), verb, hit[0], hit[1], hit[2]);
        float device[3], head[3], from[3];
        if (positions_ && positions_(l.device, device, head)) {
            LaserOrigin(device, head, hit, from);
            std::fprintf(out_, " %.4f %.4f %.4f", from[0], from[1], from[2]);
        }
        std::fputc('\n', out_);
    }

    void Release(int side) {
        if (!lasers_[side].pressed) return;
        lasers_[side].pressed = false;
        Say(side, "up");
    }

    void Leave(int side) {
        physical_[side] = false;
        if (!lasers_[side].on) return;
        lasers_[side] = Laser{};
        std::fprintf(out_, "%s end\n", Name(side));
    }
};

}  // namespace kbglass
