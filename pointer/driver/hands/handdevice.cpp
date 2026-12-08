// pointer/driver/hands/handdevice.h
#include "handdevice.h"

#include <cstdio>

using namespace vr;

namespace fthand {

namespace {

// Each button's input path and whether that hand's Frame controller has it
// (frame_controller_profile.json: "side").
struct BtnPath {
    Btn btn;
    const char *path;
    bool left, right, value;
};
constexpr BtnPath kPaths[] = {
    {Btn::Trigger, "/input/trigger", true, true, true},
    {Btn::Grip, "/input/grip", true, true, true},
    {Btn::A, "/input/a", false, true, false},
    {Btn::B, "/input/b", false, true, false},
    {Btn::X, "/input/x", false, true, false},
    {Btn::Y, "/input/y", false, true, false},
    {Btn::DpadUp, "/input/dpad_up", true, false, false},
    {Btn::DpadDown, "/input/dpad_down", true, false, false},
    {Btn::DpadLeft, "/input/dpad_left", true, false, false},
    {Btn::DpadRight, "/input/dpad_right", true, false, false},
    {Btn::Menu, "/input/menu", false, true, false},
    {Btn::View, "/input/view", true, false, false},
    {Btn::System, "/input/system", true, true, false},
    {Btn::Bumper, "/input/bumper", true, true, false},
    {Btn::Thumbstick, "/input/thumbstick", true, true, false},
};

VRBoneTransform_t ToBone(const Pose &p) {
    VRBoneTransform_t b;
    b.position = {{float(p.p.x), float(p.p.y), float(p.p.z), 1.f}};
    b.orientation = {float(p.q.w), float(p.q.x), float(p.q.y), float(p.q.z)};
    return b;
}

}  // namespace

EVRInitError HandDevice::Activate(uint32_t objectId) {
    id_ = objectId;
    auto props = VRProperties();
    const PropertyContainerHandle_t c = props->TrackedDeviceToPropertyContainer(objectId);
    container_ = c;
    props->SetStringProperty(c, Prop_ModelNumber_String, "Frametop hand");
    props->SetStringProperty(c, Prop_ManufacturerName_String, "Frametop");
    props->SetStringProperty(c, Prop_SerialNumber_String, Serial());
    props->SetStringProperty(c, Prop_RegisteredDeviceType_String, right_ ? "frametop/ft_hand_right" : "frametop/ft_hand_left");
    // The Frame's own type and profile: its bindings, and SteamVR's remapping of other controllers' to it.
    props->SetStringProperty(c, Prop_ControllerType_String, "frame_controller");
    props->SetStringProperty(c, Prop_InputProfilePath_String, "{frame_controller}/input/frame_controller_profile.json");
    props->SetStringProperty(c, Prop_RenderModelName_String,
                             right_ ? "{ft_pointer}/rendermodels/ft_hand_right" : "{ft_pointer}/rendermodels/ft_hand_left");
    props->SetInt32Property(c, Prop_DeviceClass_Int32, TrackedDeviceClass_Controller);
    // Its hand, always; the priority says whether it wants that role (handdevice.h).
    props->SetInt32Property(c, Prop_ControllerRoleHint_Int32, right_ ? TrackedControllerRole_RightHand : TrackedControllerRole_LeftHand);
    props->SetInt32Property(c, Prop_ControllerHandSelectionPriority_Int32, kYield);
    props->SetBoolProperty(c, Prop_NeverTracked_Bool, false);
    props->SetBoolProperty(c, Prop_DeviceProvidesBatteryStatus_Bool, false);
    props->SetBoolProperty(c, Prop_Identifiable_Bool, false);

    auto input = VRDriverInput();
    for (const BtnPath &p : kPaths) {
        if (!(right_ ? p.right : p.left)) continue;
        Button &b = buttons_[int(p.btn)];
        const std::string base = p.path;
        input->CreateBooleanComponent(c, (base + "/click").c_str(), &b.click);
        input->CreateBooleanComponent(c, (base + "/touch").c_str(), &b.touch);
        if (p.value) input->CreateScalarComponent(c, (base + "/value").c_str(), &b.value, VRScalarType_Absolute, VRScalarUnits_NormalizedOneSided);
    }
    input->CreateScalarComponent(c, "/input/thumbstick/x", &stickX_, VRScalarType_Absolute, VRScalarUnits_NormalizedTwoSided);
    input->CreateScalarComponent(c, "/input/thumbstick/y", &stickY_, VRScalarType_Absolute, VRScalarUnits_NormalizedTwoSided);
    input->CreateSkeletonComponent(c, right_ ? "/input/skeleton/right" : "/input/skeleton/left",
                                   right_ ? "/skeleton/hand/right" : "/skeleton/hand/left", "/pose/raw",
                                   VRSkeletalTracking_Full, nullptr, 0, &skeleton_);
    input->CreateHapticComponent(c, "/output/haptic", &haptic_);
    VRDriverLog()->Log(right_ ? "ft_pointer: right hand controller activated" : "ft_pointer: left hand controller activated");
    return VRInitError_None;
}

void HandDevice::Update(const HandState &s) {
    if (id_ == k_unTrackedDeviceIndexInvalid) return;
    if (s.connected != connected_) {
        ++flips_;
        char line[128];
        std::snprintf(line, sizeof line, "ft_pointer: %s hand controller %s (role change %d)", right_ ? "right" : "left",
                      s.connected ? "connected" : "gone", flips_);
        VRDriverLog()->Log(line);
        // Claim the hand before connecting; give it back when going.
        VRProperties()->SetInt32Property(container_, Prop_ControllerHandSelectionPriority_Int32, s.connected ? kClaim : kYield);
        connected_ = s.connected;
        claimFrames_ = s.connected ? kClaimFrames : 0;
    }
    DriverPose_t pose{};
    pose.qWorldFromDriverRotation.w = 1;
    pose.qDriverFromHeadRotation.w = 1;
    pose.vecPosition[0] = s.raw.p.x, pose.vecPosition[1] = s.raw.p.y, pose.vecPosition[2] = s.raw.p.z;
    pose.qRotation = {s.raw.q.w, s.raw.q.x, s.raw.q.y, s.raw.q.z};
    const bool ok = s.connected && s.tracked;
    if (ok) {
        // SteamVR moves the pose on from when it was to when it's shown (motion.h).
        pose.vecVelocity[0] = s.velocity.x, pose.vecVelocity[1] = s.velocity.y, pose.vecVelocity[2] = s.velocity.z;
        pose.poseTimeOffset = -s.age;
    }
    pose.poseIsValid = ok;
    pose.result = ok ? TrackingResult_Running_OK : s.connected ? TrackingResult_Running_OutOfRange : TrackingResult_Uninitialized;
    pose.deviceIsConnected = s.connected;
    pose_ = pose;
    // Connected, every frame; gone, once (as ft_pointer).
    if (s.connected || !reportedOff_) {
        VRServerDriverHost()->TrackedDevicePoseUpdated(id_, pose_, sizeof(DriverPose_t));
        reportedOff_ = !s.connected;
    }

    auto input = VRDriverInput();
    for (int i = 0; i < kBtnCount; ++i) {
        Button &b = buttons_[i];
        if (!b.click) continue;
        const bool on = s.connected && s.pressed[i];
        const bool touched = on || (Btn(i) == Btn::Thumbstick && s.connected && s.stickTouched) ||
                             (Btn(i) == Btn::Trigger && claimFrames_ > 0);
        if (!inputsSent_ || on != b.sent) {
            input->UpdateBooleanComponent(b.click, on, 0);
            if (b.value) input->UpdateScalarComponent(b.value, on ? 1.f : 0.f, 0);
            b.sent = on;
        }
        if (!inputsSent_ || touched != b.sentTouch) input->UpdateBooleanComponent(b.touch, b.sentTouch = touched, 0);
    }
    const double x = s.connected ? s.stickX : 0, y = s.connected ? s.stickY : 0;
    if (!inputsSent_ || x != sentX_) input->UpdateScalarComponent(stickX_, float(sentX_ = x), 0);
    if (!inputsSent_ || y != sentY_) input->UpdateScalarComponent(stickY_, float(sentY_ = y), 0);
    inputsSent_ = true;
    if (claimFrames_ > 0) --claimFrames_;

    if (s.connected && s.haveBones) {
        VRBoneTransform_t bones[kBones];
        for (int i = 0; i < kBones; ++i) bones[i] = ToBone(s.bones[i]);
        input->UpdateSkeletonComponent(skeleton_, VRSkeletalMotionRange_WithController, bones, kBones);
        input->UpdateSkeletonComponent(skeleton_, VRSkeletalMotionRange_WithoutController, bones, kBones);
    }
}

}  // namespace fthand
