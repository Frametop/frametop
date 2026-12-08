// One tracked hand as a Frame controller in SteamVR (pointer/driver/hands/README.md): the Frame's
// own controller type and input profile, so games bind it as they bind the Frame's controllers,
// with an invisible render model that has the Frame model's pose components (tip, grip, ...), and
// a skeleton input with the hand's bones. HandControllers decides what it shows; this only says
// it to SteamVR.
//
// Its hand role is fixed (the role hint is its hand from the start, never OptOut: UmeFrame found a
// hand device hinted OptOut stuck with no clicks at all). Which device of a side SteamVR gives the
// role to is its hand selection priority: kClaim while connected, kYield while a real controller
// is in that hand, which also reports it disconnected (UmeFrame's way, github.com/Minty245/UmeFrame).
#pragma once

#include "buttonmap.h"
#include "skeleton.h"

#include <openvr_driver.h>

namespace fthand {

// The Frame controller buttons a hand device has (Btn's, but None and Stick).
constexpr int kBtnCount = int(Btn::Stick);

// What the device shows this frame.
struct HandState {
    bool connected = false;   // the hand's controller in SteamVR (else gone, its hand role given back)
    bool tracked = false;     // the pose is the hand's now (else held, as out of range)
    Pose raw;                 // the raw pose in SteamVR's driver space
    Vec3 velocity;            // m/s, in the same space (motion.h)
    double age = 0;           // how old what raw shows is (s): SteamVR moves it on by this at velocity
    bool haveBones = false;
    Pose bones[kBones];
    bool pressed[kBtnCount] = {};   // indexed by int(Btn)
    double stickX = 0, stickY = 0;
    bool stickTouched = false;
};

class HandDevice : public vr::ITrackedDeviceServerDriver {
public:
    explicit HandDevice(bool right) : right_(right) {}

    const char *Serial() const { return right_ ? "ft_hand_right" : "ft_hand_left"; }
    uint32_t Id() const { return id_; }

    vr::EVRInitError Activate(uint32_t objectId) override;
    void Deactivate() override { id_ = vr::k_unTrackedDeviceIndexInvalid; }
    void EnterStandby() override {}
    void *GetComponent(const char *) override { return nullptr; }
    void DebugRequest(const char *, char *response, uint32_t size) override {
        if (size) response[0] = 0;
    }
    vr::DriverPose_t GetPose() override { return pose_; }

    // Once per server frame.
    void Update(const HandState &s);

    // Hand selection priorities: above any controller's (SteamVR picks the highest), and below.
    static constexpr int32_t kClaim = 1000, kYield = -1000;
    // How many times it connected or went: each moves a hand role (held.h on why that's counted).
    int Flips() const { return flips_; }

private:
    struct Button {
        vr::VRInputComponentHandle_t click = 0, touch = 0, value = 0;
        bool sent = false, sentTouch = false;
    };
    bool right_;
    uint32_t id_ = vr::k_unTrackedDeviceIndexInvalid;
    vr::PropertyContainerHandle_t container_ = vr::k_ulInvalidPropertyContainer;
    vr::DriverPose_t pose_{};
    bool connected_ = false, reportedOff_ = false, inputsSent_ = false;
    int flips_ = 0;
    // SteamVR gives a hand role to a connected controller only once it sends input, not when it
    // connects (tested 2026-12-06: a connected, tracked controller stayed roleless until its
    // trigger moved). So a hand that connects touches its trigger for a few frames: a touch takes
    // the role without clicking anything.
    static constexpr int kClaimFrames = 12;
    int claimFrames_ = 0;
    Button buttons_[kBtnCount];
    vr::VRInputComponentHandle_t stickX_ = 0, stickY_ = 0, skeleton_ = 0, haptic_ = 0;
    double sentX_ = 0, sentY_ = 0;
};

}  // namespace fthand
