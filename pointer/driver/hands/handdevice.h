// One tracked hand as a Frame controller in SteamVR (pointer/driver/hands/README.md): the Frame's
// own controller type and input profile, so games bind it as they bind the Frame's controllers,
// with an invisible render model that has the Frame model's pose components (tip, grip, ...), and
// a skeleton input with the hand's bones. HandControllers decides what it shows; this only says
// it to SteamVR.
#pragma once

#include "buttonmap.h"
#include "skeleton.h"

#include <openvr_driver.h>

namespace fthand {

// The Frame controller buttons a hand device has (Btn's, but None and Stick).
constexpr int kBtnCount = int(Btn::Stick);

// What the device shows this frame.
struct HandState {
    bool connected = false;   // a hand controller in the game (else gone, and its hand role given back)
    bool tracked = false;     // the pose is the hand's now (else held, as out of range)
    Pose raw;                 // the raw pose in SteamVR's driver space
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

private:
    struct Button {
        vr::VRInputComponentHandle_t click = 0, touch = 0, value = 0;
        bool sent = false, sentTouch = false;
    };
    bool right_;
    uint32_t id_ = vr::k_unTrackedDeviceIndexInvalid;
    vr::PropertyContainerHandle_t container_ = vr::k_ulInvalidPropertyContainer;
    vr::DriverPose_t pose_{};
    bool hinted_ = false, reportedOff_ = false, inputsSent_ = false;
    Button buttons_[kBtnCount];
    vr::VRInputComponentHandle_t stickX_ = 0, stickY_ = 0, skeleton_ = 0, haptic_ = 0;
    double sentX_ = 0, sentY_ = 0;
};

}  // namespace fthand
