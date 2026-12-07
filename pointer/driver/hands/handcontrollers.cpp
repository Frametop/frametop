// pointer/driver/hands/handcontrollers.h
#include "handcontrollers.h"

#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>

using namespace vr;

namespace fthand {

namespace {

double Monotonic() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return double(ts.tv_sec) + double(ts.tv_nsec) * 1e-9;
}

Pose PoseOf(const HmdMatrix34_t &m) {
    md::Basis b{{m.m[0][0], m.m[1][0], m.m[2][0]}, {m.m[0][1], m.m[1][1], m.m[2][1]}, {m.m[0][2], m.m[1][2], m.m[2][2]}};
    return {{m.m[0][3], m.m[1][3], m.m[2][3]}, FromBasis(b)};
}

std::string MapPath() {
    const char *home = std::getenv("HOME");
    return std::string(home ? home : "") + "/.config/frametop/hand-buttons.conf";
}

constexpr double kOtherNear = 0.15, kOtherFar = 0.22;   // another controller in the hand (m)
constexpr double kHandStale = 0.3;                      // no frame for this long: the hand is lost (s)

}  // namespace

void HandControllers::Add() {
    for (Side &s : side_)
        VRServerDriverHost()->TrackedDeviceAdded(s.device.Serial(), TrackedDeviceClass_Controller, &s.device);
}

void HandControllers::RunFrame() {
    const double now = Monotonic();
    CheckGate(now);
    CheckMap(now);
    ReadHands(now);
    CheckOtherControllers(now);
    for (Side &s : side_) {
        if (now - s.seenAt > kHandStale) {
            // Lost: the pose holds, out of range, and the chord lets go after its own wait.
            s.state.tracked = false;
            HandSample lost;
            lost.t = now;
            if (!s.chords.Update(lost)) {
                std::memset(s.state.pressed, 0, sizeof s.state.pressed);
                s.stick = StickTracker();
                s.state.stickX = s.state.stickY = 0, s.state.stickTouched = false;
            }
        }
        s.state.connected = gate_ && s.seen && !s.otherHeld;
        s.device.Update(s.state);
    }
}

void HandControllers::CheckGate(double now) {
    if (now - gateAt_ < 0.5) return;
    gateAt_ = now;
    const bool on = access((fh::RuntimeDir() + "/controllers").c_str(), F_OK) == 0;
    if (on == gate_) return;
    gate_ = on;
    VRDriverLog()->Log(on ? "ft_pointer: hand controllers on (Frametop paused for a game)" : "ft_pointer: hand controllers off");
    for (Side &s : side_) {
        s.seen = false;   // each connects again once its hand is seen
        s.chords.Reset();
        std::memset(s.state.pressed, 0, sizeof s.state.pressed);
    }
}

void HandControllers::CheckMap(double now) {
    if (now - mapAt_ < 1.0) return;
    mapAt_ = now;
    const std::string path = MapPath();
    struct stat st;
    const bool there = stat(path.c_str(), &st) == 0;
    const time_t mtime = there ? st.st_mtime : 0;
    const off_t size = there ? st.st_size : -2;
    if (mtime == mapMtime_ && size == mapSize_) return;
    mapMtime_ = mtime, mapSize_ = size;
    std::string text;
    if (there) {
        std::ifstream f(path);
        std::stringstream ss;
        ss << f.rdbuf();
        text = ss.str();
    }
    std::vector<std::string> errors;
    map_ = ParseButtonMap(text, &errors);
    for (const std::string &e : errors) VRDriverLog()->Log(("ft_pointer: hand-buttons.conf " + e).c_str());
    VRDriverLog()->Log(there ? "ft_pointer: hand buttons from ~/.config/frametop/hand-buttons.conf"
                             : "ft_pointer: hand buttons: the defaults");
    for (int r = 0; r < 2; ++r) side_[r].chords.SetMapped(map_.Chords(r));
}

void HandControllers::ReadHands(double now) {
    static fh_hands_v2_t copy;
    if (!hands_.Read(&copy, sizeof copy, offsetof(fh_hands_t, seq))) return;
    if (copy.v1.seq == seq_ && hands_.opens == opens_) return;
    seq_ = copy.v1.seq, opens_ = hands_.opens;
    if (copy.v1.version < 2 || hands_.Size() < sizeof(fh_hands_v2_t)) return;   // no skeleton in it

    // The head when the cameras took the frames.
    const double capture = double(copy.v1.capture_ns) * 1e-9;
    const double age = std::fmin(0.2, std::fmax(0.0, now - capture));
    TrackedDevicePose_t hmd{};
    VRServerDriverHost()->GetRawTrackedDevicePoses(float(-age), &hmd, 1);
    if (!hmd.bPoseIsValid) return;
    const Pose head = PoseOf(hmd.mDeviceToAbsoluteTracking);

    for (uint32_t k = 0; k < copy.v1.nhands && k < FH_HANDS_MAX_HANDS; ++k) {
        const fh_hand_fit_t &fit = copy.fits[k];
        if (!(fit.flags & FH_FIT_VALID)) continue;
        Side &s = side_[(fit.flags & FH_FIT_RIGHT) ? 1 : 0];
        HandJoints h;
        h.right = fit.flags & FH_FIT_RIGHT;
        for (int j = 0; j < 21; ++j) {
            const fh_joint_t &jt = fit.joints[j];
            h.joint[j] = {{jt.p[0], jt.p[1], jt.p[2]}, Normalized({jt.q[3], jt.q[0], jt.q[1], jt.q[2]})};
        }
        s.ctl = ToController(h, head);
        s.seenAt = now;
        if (gate_) s.seen = true;
        s.state.tracked = true;
        s.state.raw = s.ctl.raw;
        s.state.haveBones = true;
        std::memcpy(s.state.bones, s.ctl.bones, sizeof s.state.bones);
        const int held = s.chords.Update(SampleOf(h.joint, capture));
        Press(s, held, s.chords.Tapped(), head, capture);
    }
}

// The buttons a held chord presses, and the drag stick.
void HandControllers::Press(Side &s, int held, bool tapped, const Pose &head, double t) {
    const bool right = &s == &side_[1];
    const Btn b = map_.For(right, held);
    const bool stick = b == Btn::Stick;
    if (held != s.logged && gate_) {
        // Each chord as it closes, and what it pressed: what a game was given (pointer/driver/hands/README.md).
        if (held) {
            std::string line = std::string("ft_pointer: ") + (right ? "right" : "left") + " hand: " + ChordName(held) + " -> " +
                               ButtonLabel(b) + (tapped ? " (tap)" : "") + (s.state.connected ? "" : " (not connected)");
            VRDriverLog()->Log(line.c_str());
        }
        s.logged = held;
    }
    s.stick.Update(stick && !tapped, s.ctl.aim.p, Rotate(head.q, {0, 0, -1}), t);
    if (stick && tapped) s.stick.Tap();
    std::memset(s.state.pressed, 0, sizeof s.state.pressed);
    if (b != Btn::None && !stick) s.state.pressed[int(b)] = true;
    if (s.stick.Click()) s.state.pressed[int(Btn::Thumbstick)] = true;
    s.state.stickX = s.stick.X(), s.state.stickY = s.stick.Y(), s.state.stickTouched = s.stick.Touched();
}

// Another controller of a side within reach of that palm: it's in that hand.
void HandControllers::CheckOtherControllers(double now) {
    if (now - othersAt_ < 0.25) return;
    othersAt_ = now;
    static TrackedDevicePose_t poses[k_unMaxTrackedDeviceCount];
    VRServerDriverHost()->GetRawTrackedDevicePoses(0, poses, k_unMaxTrackedDeviceCount);
    auto props = VRProperties();
    double nearest[2] = {1e9, 1e9};
    for (uint32_t i = 1; i < k_unMaxTrackedDeviceCount; ++i) {
        if (i == side_[0].device.Id() || i == side_[1].device.Id()) continue;
        const TrackedDevicePose_t &p = poses[i];
        if (!p.bPoseIsValid || !p.bDeviceIsConnected || p.eTrackingResult != TrackingResult_Running_OK) continue;
        const PropertyContainerHandle_t c = props->TrackedDeviceToPropertyContainer(i);
        ETrackedPropertyError err;
        if (props->GetInt32Property(c, Prop_DeviceClass_Int32, &err) != TrackedDeviceClass_Controller) continue;
        if (props->GetStringProperty(c, Prop_ControllerType_String, &err) == "ft_pointer") continue;   // the 3D mouse
        const int32_t hint = props->GetInt32Property(c, Prop_ControllerRoleHint_Int32, &err);
        const Vec3 at{p.mDeviceToAbsoluteTracking.m[0][3], p.mDeviceToAbsoluteTracking.m[1][3], p.mDeviceToAbsoluteTracking.m[2][3]};
        for (int r = 0; r < 2; ++r) {
            const bool sideOk = hint == (r ? TrackedControllerRole_RightHand : TrackedControllerRole_LeftHand) ||
                                (hint != TrackedControllerRole_LeftHand && hint != TrackedControllerRole_RightHand);
            if (sideOk) nearest[r] = std::fmin(nearest[r], md::Length(at - side_[r].ctl.palm));
        }
    }
    for (int r = 0; r < 2; ++r) {
        Side &s = side_[r];
        if (now - s.seenAt > kHandStale) continue;   // where the hand is isn't known: as it was
        const bool held = s.otherHeld ? nearest[r] < kOtherFar : nearest[r] < kOtherNear;
        if (held != s.otherHeld)
            VRDriverLog()->Log(held ? (r ? "ft_pointer: a controller is in the right hand" : "ft_pointer: a controller is in the left hand")
                                    : (r ? "ft_pointer: the right hand is free" : "ft_pointer: the left hand is free"));
        s.otherHeld = held;
    }
}

}  // namespace fthand
