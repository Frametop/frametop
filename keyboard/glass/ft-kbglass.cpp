// ft-kbglass: the glass over Full Keyboard, which every laser types on.
//
// Full Keyboard takes SteamVR's laser only in the dashboard. So Frametop lays an invisible overlay
// of its own a hair in front of the keyboard's panel: the hands', controllers', 3D mouse's and
// gaze's lasers all land on that, in the dashboard and out of it, as on any Frametop panel. What
// they do there goes to ft-kbhost, which runs this (keyboard/host/glass.py) and passes it to the
// keyboard as its hosted protocol's forwarded pointer (keyboard/host/touch.py).
//
// It runs on the SteamOS host, linked as the SteamVR driver is (build.sh), and ends with its stdin.
//   stdin:  place M W H    the panel's pose (3x4, row-major, standing) and size in metres
//           show | hide
//           hold 1 | 0     a handle drag: stay where it is, wide, whatever "place" says, so the
//                          laser keeps meeting the plane the drag began in; then back on the panel
//   stdout: SIDE hover|press|move|up X Y Z    left or right, the point in the standing universe
//           SIDE end                          the laser left
//           SIDE scroll DX DY
#include <openvr.h>

#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

namespace {

constexpr float kLift = 0.002f;      // metres in front of the panel
constexpr float kHoldWide = 4.0f;    // times the panel's size while held
constexpr int kW = 512;              // the picture's width, and the mouse scale's
constexpr int64_t kSettleMs = 60;    // after a resize: points from before it are dropped
constexpr int64_t kKeepMs = 250;     // a still laser says where it is again this often (touch.py's IDLE, STUCK)
constexpr int64_t kKeepMaxMs = 30000; // ...a press for at most this long: its release was lost

int64_t NowMs() {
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
    float u = 0, v = 0;
    int64_t saidMs = 0, pressMs = 0;
};

class Glass {
public:
    Glass(vr::IVROverlay *ov, vr::VROverlayHandle_t h) : ov_(ov), h_(h) {}

    bool visible() const { return visible_; }

    void Command(const char *line) {
        Panel p;
        auto &m = p.pose.m;
        if (std::sscanf(line, "place %f %f %f %f %f %f %f %f %f %f %f %f %f %f", &m[0][0], &m[0][1], &m[0][2], &m[0][3],
                        &m[1][0], &m[1][1], &m[1][2], &m[1][3], &m[2][0], &m[2][1], &m[2][2], &m[2][3], &p.width,
                        &p.height) == 14) {
            panel_ = p;
            if (!held_) Place();
        } else if (!std::strcmp(line, "show")) {
            visible_ = true;
            Place();
        } else if (!std::strcmp(line, "hide")) {
            visible_ = held_ = false;
            ov_->HideOverlay(h_);
            for (int s = 0; s < 2; ++s) Leave(s);
        } else if (!std::strcmp(line, "hold 1") || !std::strcmp(line, "hold 0")) {
            held_ = line[5] == '1';
            settleMs_ = NowMs() + kSettleMs;
            Place();
        }
    }

    void Event(const vr::VREvent_t &ev, int side) {
        Laser &l = lasers_[side];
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
                std::printf("%s scroll %.3f %.3f\n", Name(side), ev.data.scroll.xdelta, ev.data.scroll.ydelta);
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
    vr::IVROverlay *ov_;
    vr::VROverlayHandle_t h_;
    Panel panel_, at_;   // the keyboard's; where the glass is (wider than that while held)
    bool visible_ = false, held_ = false;
    int64_t settleMs_ = 0;
    int texH_ = 0;
    Laser lasers_[2];

    static const char *Name(int side) { return side ? "right" : "left"; }

    void Point(Laser &l, const vr::VREvent_t &ev) const {
        if (texH_ < 1) return;
        l.u = ev.data.mouse.x / kW, l.v = 1 - ev.data.mouse.y / float(texH_);   // (OpenVR's mouse origin is bottom left)
    }

    void Place() {
        if (!visible_ || !panel_.known()) return;
        Texture();
        if (held_) {
            if (!at_.known()) at_ = panel_;
            else at_.width = panel_.width, at_.height = panel_.height;
            at_.width *= kHoldWide, at_.height *= kHoldWide;
        } else {
            at_ = panel_;
        }
        vr::HmdMatrix34_t t = at_.pose;
        for (int r = 0; r < 3; ++r) t.m[r][3] += t.m[r][2] * kLift;
        ov_->SetOverlayTransformAbsolute(h_, vr::TrackingUniverseStanding, &t);
        ov_->SetOverlayWidthInMeters(h_, at_.width);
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
        std::printf("%s %s %.4f %.4f %.4f\n", Name(side), verb, m[0][3] + m[0][0] * x + m[0][1] * y,
                    m[1][3] + m[1][0] * x + m[1][1] * y, m[2][3] + m[2][0] * x + m[2][1] * y);
    }

    void Release(int side) {
        if (!lasers_[side].pressed) return;
        lasers_[side].pressed = false;
        Say(side, "up");
    }

    void Leave(int side) {
        if (!lasers_[side].on) return;
        lasers_[side] = Laser{};
        std::printf("%s end\n", Name(side));
    }
};

}  // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    // As Frametop's other SteamVR clients: background first, so we never start vrserver.
    vr::EVRInitError err = vr::VRInitError_None;
    vr::VR_Init(&err, vr::VRApplication_Background);
    if (err == vr::VRInitError_None) {
        vr::VR_Shutdown();
        vr::VR_Init(&err, vr::VRApplication_Overlay);
    }
    if (err != vr::VRInitError_None) {
        std::fprintf(stderr, "ft-kbglass: SteamVR: %s\n", vr::VR_GetVRInitErrorAsEnglishDescription(err));
        return 1;
    }
    vr::IVROverlay *ov = vr::VROverlay();
    vr::VROverlayHandle_t h = vr::k_ulOverlayHandleInvalid;
    if (ov->CreateOverlay("frametop.kbglass", "Frametop: the glass over the keyboard", &h) != vr::VROverlayError_None) {
        std::fprintf(stderr, "ft-kbglass: can't create the overlay (another copy running?)\n");
        return 1;
    }
    ov->SetOverlaySortOrder(h, 16);   // (over frunner's search, 14, which opens with the keyboard)
    ov->SetOverlayInputMethod(h, vr::VROverlayInputMethod_Mouse);
    ov->SetOverlayFlag(h, vr::VROverlayFlags_MakeOverlaysInteractiveIfVisible, true);
    ov->SetOverlayFlag(h, vr::VROverlayFlags_MultiCursor, true);   // (both hands type at once)
    ov->SetOverlayFlag(h, vr::VROverlayFlags_SendVRSmoothScrollEvents, true);
    ov->SetOverlayFlag(h, vr::VROverlayFlags_NoBackside, true);

    Glass glass(ov, h);
    fcntl(STDIN_FILENO, F_SETFL, fcntl(STDIN_FILENO, F_GETFL) | O_NONBLOCK);
    std::string in;
    for (bool run = true; run;) {
        char buf[4096];
        ssize_t n;
        while ((n = read(STDIN_FILENO, buf, sizeof buf)) > 0) in.append(buf, size_t(n));
        if (n == 0) break;   // ft-kbhost went
        for (size_t nl; (nl = in.find('\n')) != std::string::npos; in.erase(0, nl + 1)) glass.Command(in.substr(0, nl).c_str());
        vr::VREvent_t ev;
        while (vr::VRSystem()->PollNextEvent(&ev, sizeof ev))
            if (ev.eventType == vr::VREvent_Quit) vr::VRSystem()->AcknowledgeQuit_Exiting(), run = false;
        while (ov->PollNextOverlayEvent(h, &ev, sizeof ev))
            if (glass.visible())
                glass.Event(ev, vr::VRSystem()->GetControllerRoleForTrackedDeviceIndex(ev.trackedDeviceIndex) ==
                                        vr::TrackedControllerRole_LeftHand ? 0 : 1);
        if (glass.visible()) glass.Keep();
        pollfd fd{STDIN_FILENO, POLLIN, 0};
        poll(&fd, 1, glass.visible() ? 8 : 1000);
    }
    ov->DestroyOverlay(h);
    vr::VR_Shutdown();
    return 0;
}
