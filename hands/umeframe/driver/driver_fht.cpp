// SteamVR driver: receives hand packets from the Frame over UDP and exposes two hand-tracking controllers
// with skeletal input (SteamVR maps it to OpenXR XR_EXT_hand_tracking), pinch inputs, a laser pose and the
// system button. Settings: %LOCALAPPDATA%\FrameHandTracking\driver.txt (Windows) or
// ~/.config/frame-hand-tracking/driver.txt, reloaded live.
#include <openvr_driver.h>

#include <algorithm>
#include <cctype>
#include <array>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <chrono>
#include <deque>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>

#ifndef _WIN32
#include <csignal>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "common/config.h"
#include "common/pacing.h"
#include "common/udp.h"
#include "fht/debug_view.h"
#include "gestures/angular_velocity.h"
#include "output/controller_handover.h"
#include "output/packet.h"
#include "output/steamvr_skeleton.h"
#include "gestures/powered_one_euro.h"
#include "gestures/one_euro.h"

#if defined(_WIN32)
#define FHT_EXPORT extern "C" __declspec(dllexport)
#else
#define FHT_EXPORT extern "C" __attribute__((visibility("default")))
#endif

using namespace fht;
namespace fs = std::filesystem;

// Where this driver runs: on the Frame itself (its own SteamVR; an arm64 Linux device), or on a PC streaming to it
// (Windows or x86 Linux). Not "Linux = the Frame": a Linux PC then neither announced itself nor got hands
// (2026-11-29, CachyOS). runs_on = frame | pc in driver.txt overrides it.
#if defined(__linux__) && defined(__aarch64__)
constexpr bool kBuiltForFrame = true;
#else
constexpr bool kBuiltForFrame = false;
#endif

namespace {

void log(const char* fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    vr::VRDriverLog()->Log((std::string("[fht] ") + buf).c_str());
}

fs::path settings_path() {
#ifdef _WIN32
    const char* base = std::getenv("LOCALAPPDATA");
    return fs::path(base ? base : ".") / "FrameHandTracking" / "driver.txt";
#else
    const char* home = std::getenv("HOME");
    return fs::path(home ? home : ".") / ".config" / "frame-hand-tracking" / "driver.txt";
#endif
}

vr::HmdQuaternion_t to_vr(Quat q) { return {q.w, q.x, q.y, q.z}; }

// OpenVR 2.12+ pose components: a pose input set relative to the device pose every frame. Steam Link's hand tracking
// puts its laser (and cone) on /pose/tip this way, so the device pose can stay the hand's own (overlays pinned to the
// hand follow it fully) while the laser keeps Meta's pointer ray. Compiles against older headers too (no tip pose:
// the laser is then the device pose, as before).
template <class In>
auto create_pose_component(In* in, vr::PropertyContainerHandle_t c, const char* name, vr::VRInputComponentHandle_t* h, int)
    -> decltype(in->CreatePoseComponent(c, name, h), bool()) {
    return in->CreatePoseComponent(c, name, h) == vr::VRInputError_None;
}
template <class In>
bool create_pose_component(In*, vr::PropertyContainerHandle_t, const char*, vr::VRInputComponentHandle_t*, long) {
    return false;
}
template <class In>
auto update_pose_component(In* in, vr::VRInputComponentHandle_t h, const vr::HmdMatrix34_t* m, int)
    -> decltype(in->UpdatePoseComponent(h, m, 0.0), void()) {
    in->UpdatePoseComponent(h, m, 0.0);
}
template <class In>
void update_pose_component(In*, vr::VRInputComponentHandle_t, const vr::HmdMatrix34_t*, long) {}

// `p` in `base`'s frame, as a 3x4 matrix (rotation, then position).
vr::HmdMatrix34_t relative_matrix(const Pose& base, const Pose& p) {
    Quat inv = conjugate(base.orientation);
    Quat q = inv * p.orientation;
    Vec3 t = rotate(inv, p.position - base.position);
    Vec3 x = rotate(q, {1, 0, 0}), y = rotate(q, {0, 1, 0}), z = rotate(q, {0, 0, 1});
    vr::HmdMatrix34_t m{};
    const Vec3 cols[3] = {x, y, z};
    for (int c = 0; c < 3; ++c) {
        m.m[0][c] = cols[c].x;
        m.m[1][c] = cols[c].y;
        m.m[2][c] = cols[c].z;
    }
    m.m[0][3] = t.x;
    m.m[1][3] = t.y;
    m.m[2][3] = t.z;
    return m;
}

// Recent headset poses, recorded every RunFrame, so hands can be attached to where the head was when the cameras
// saw them (SteamVR doesn't promise to look back in time for a negative prediction).
class HeadHistory {
public:
    void add(std::chrono::steady_clock::time_point t, const vr::TrackedDevicePose_t& p) {
        if (!p.bPoseIsValid) return;
        h_.push_back({t, p});
        while (!h_.empty() && t - h_.front().t > std::chrono::seconds(1)) h_.pop_front();
    }
    // Pose at time `t` (interpolated); false if the history doesn't reach back that far.
    bool at(std::chrono::steady_clock::time_point t, vr::TrackedDevicePose_t& out) const {
        if (h_.size() < 2 || t < h_.front().t) return false;
        for (size_t i = h_.size() - 1; i > 0; --i) {
            const Entry& a = h_[i - 1];
            const Entry& b = h_[i];
            if (t < a.t) continue;
            double span = std::chrono::duration<double>(b.t - a.t).count();
            float f = span > 0 ? static_cast<float>(std::chrono::duration<double>(t - a.t).count() / span) : 1.0f;
            f = std::min(1.0f, std::max(0.0f, f));
            out = b.p;
            Quat qa = quat_of(a.p.mDeviceToAbsoluteTracking.m), qb = quat_of(b.p.mDeviceToAbsoluteTracking.m);
            if (qa.w * qb.w + qa.x * qb.x + qa.y * qb.y + qa.z * qb.z < 0) qb = {-qb.w, -qb.x, -qb.y, -qb.z};
            Quat q{qa.w + (qb.w - qa.w) * f, qa.x + (qb.x - qa.x) * f, qa.y + (qb.y - qa.y) * f, qa.z + (qb.z - qa.z) * f};
            float n = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
            q = {q.w / n, q.x / n, q.y / n, q.z / n};
            float (&m)[3][4] = out.mDeviceToAbsoluteTracking.m;
            const float (&ma)[3][4] = a.p.mDeviceToAbsoluteTracking.m;
            const float (&mb)[3][4] = b.p.mDeviceToAbsoluteTracking.m;
            for (int r = 0; r < 3; ++r) m[r][3] = ma[r][3] + (mb[r][3] - ma[r][3]) * f;
            float w = q.w, x = q.x, y = q.y, z = q.z;
            m[0][0] = 1 - 2 * (y * y + z * z), m[0][1] = 2 * (x * y - w * z), m[0][2] = 2 * (x * z + w * y);
            m[1][0] = 2 * (x * y + w * z), m[1][1] = 1 - 2 * (x * x + z * z), m[1][2] = 2 * (y * z - w * x);
            m[2][0] = 2 * (x * z - w * y), m[2][1] = 2 * (y * z + w * x), m[2][2] = 1 - 2 * (x * x + y * y);
            return true;
        }
        return false;
    }
    static Quat quat_of(const float m[3][4]) {
        float tr = m[0][0] + m[1][1] + m[2][2];
        if (tr > 0) {
            float s = std::sqrt(tr + 1.0f) * 2;
            return {0.25f * s, (m[2][1] - m[1][2]) / s, (m[0][2] - m[2][0]) / s, (m[1][0] - m[0][1]) / s};
        }
        if (m[0][0] > m[1][1] && m[0][0] > m[2][2]) {
            float s = std::sqrt(1.0f + m[0][0] - m[1][1] - m[2][2]) * 2;
            return {(m[2][1] - m[1][2]) / s, 0.25f * s, (m[0][1] + m[1][0]) / s, (m[0][2] + m[2][0]) / s};
        }
        if (m[1][1] > m[2][2]) {
            float s = std::sqrt(1.0f + m[1][1] - m[0][0] - m[2][2]) * 2;
            return {(m[0][2] - m[2][0]) / s, (m[0][1] + m[1][0]) / s, 0.25f * s, (m[1][2] + m[2][1]) / s};
        }
        float s = std::sqrt(1.0f + m[2][2] - m[0][0] - m[1][1]) * 2;
        return {(m[1][0] - m[0][1]) / s, (m[0][2] + m[2][0]) / s, (m[1][2] + m[2][1]) / s, 0.25f * s};
    }

private:
    struct Entry {
        std::chrono::steady_clock::time_point t;
        vr::TrackedDevicePose_t p;
    };
    std::deque<Entry> h_;
};

// Latest packet, shared between the UDP thread and RunFrame.
struct Inbox {
    std::mutex m;
    wire::Packet packet{};
    bool have = false;
    std::chrono::steady_clock::time_point received{};
    wire::Packet ahead{};  // the latest look-ahead packet (wire::kAhead), kept apart so it never hides a real one
    bool have_ahead = false;
};

int64_t steady_ns(std::chrono::steady_clock::time_point t) {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(t.time_since_epoch()).count();
}

// ------------------------------------------------------------------ Hand device

class HandDevice : public vr::ITrackedDeviceServerDriver {
    struct Sample {  // one camera frame for interpolation (smoothed, in the room)
        int64_t ts, arrived;
        HandState hs;
        Pose aim;
    };

public:
    HandDevice(Side side, std::string profile) : side_(side), profile_(std::move(profile)) {}

    const char* serial() const { return side_ == Side::Left ? "FHT-HAND-L" : "FHT-HAND-R"; }

    vr::EVRInitError Activate(uint32_t id) override {
        id_ = id;
        auto* props = vr::VRProperties();
        auto c = props->TrackedDeviceToPropertyContainer(id);
        bool left = side_ == Side::Left;
        props->SetStringProperty(c, vr::Prop_TrackingSystemName_String, "fht");
        props->SetStringProperty(c, vr::Prop_ManufacturerName_String, "UmeFrame");
        props->SetStringProperty(c, vr::Prop_ModelNumber_String, left ? "FHT Hand (Left)" : "FHT Hand (Right)");
        props->SetStringProperty(c, vr::Prop_SerialNumber_String, serial());
        // input_profile: "plain" = fht_hand with our own bindings (dashboard, The Lab); "remapped" = the same plus
        // remapping of games' Index / Touch bindings, so games with no fht_hand bindings still get the hands and
        // their fingers. Default: remapped on both (2026-12-01: the Frame's dashboard pinch works with it now, and
        // standalone games like VRChat need it; an early version broke that pinch). Read when SteamVR starts.
        const char* ours = profile_ == "remapped" ? "{fht}/input/fht_hand_profile_pc.json" : "{fht}/input/fht_hand_profile.json";
        props->SetStringProperty(c, vr::Prop_ControllerType_String, "fht_hand");
        props->SetStringProperty(c, vr::Prop_InputProfilePath_String, ours);
        log("%s: input profile %s (%s)", serial(), profile_.c_str(), ours);
        props->SetInt32Property(c, vr::Prop_ControllerRoleHint_Int32,
                                left ? vr::TrackedControllerRole_LeftHand : vr::TrackedControllerRole_RightHand);
        props->SetInt32Property(c, vr::Prop_DeviceClass_Int32, vr::TrackedDeviceClass_Controller);
        props->SetBoolProperty(c, vr::Prop_DeviceProvidesBatteryStatus_Bool, false);
        props->SetBoolProperty(c, vr::Prop_WillDriftInYaw_Bool, false);
        // Hand-tracked: no controller to draw (games draw hands from the skeleton). Swappable via driver.txt.
        props->SetStringProperty(c, vr::Prop_RenderModelName_String, render_model_.c_str());

        auto* in = vr::VRDriverInput();
        const char* names[4] = {"index", "middle", "ring", "pinky"};
        for (int i = 0; i < 4; ++i) {
            std::string base = std::string("/input/") + names[i] + "_pinch";
            in->CreateScalarComponent(c, (base + "/value").c_str(), &pinch_value_[i], vr::VRScalarType_Absolute,
                                      vr::VRScalarUnits_NormalizedOneSided);
            in->CreateBooleanComponent(c, (base + "/click").c_str(), &pinch_click_[i]);
        }
        in->CreateScalarComponent(c, "/input/grip/value", &grip_value_, vr::VRScalarType_Absolute,
                                  vr::VRScalarUnits_NormalizedOneSided);
        in->CreateBooleanComponent(c, "/input/grip/click", &grip_click_);
        in->CreateBooleanComponent(c, "/input/system/click", &system_click_);
        in->CreateBooleanComponent(c, "/input/passthrough/click", &passthrough_click_);
        // Meta's microgestures: thumb tap (also sent as the index pinch by default); swipes = thumbstick flicks.
        // The stick's click and touch are pointing (index out, others curled), as Steam Link's index_point.
        in->CreateBooleanComponent(c, "/input/thumb_tap/click", &tap_click_);
        in->CreateScalarComponent(c, "/input/swipe/x", &swipe_x_, vr::VRScalarType_Absolute,
                                  vr::VRScalarUnits_NormalizedTwoSided);
        in->CreateScalarComponent(c, "/input/swipe/y", &swipe_y_, vr::VRScalarType_Absolute,
                                  vr::VRScalarUnits_NormalizedTwoSided);
        in->CreateBooleanComponent(c, "/input/swipe/click", &swipe_click_);
        in->CreateBooleanComponent(c, "/input/swipe/touch", &swipe_touch_);
        vr::EVRInputError e = in->CreateSkeletonComponent(
            c, left ? "/input/skeleton/left" : "/input/skeleton/right",
            left ? "/skeleton/hand/left" : "/skeleton/hand/right", "/pose/raw", vr::VRSkeletalTracking_Full,
            nullptr, 0, &skeleton_);
        if (e != vr::VRInputError_None) log("CreateSkeletonComponent failed (%d) for %s", e, serial());
        tip_ok_ = create_pose_component(in, c, "/pose/tip", &tip_, 0);
        log("%s laser: %s", serial(), tip_ok_ ? "on /pose/tip (the device pose stays the hand's own)"
                                              : "the device pose (this SteamVR or build has no pose components)");
        return vr::VRInitError_None;
    }

    void Deactivate() override { id_ = vr::k_unTrackedDeviceIndexInvalid; }
    void EnterStandby() override {}
    void* GetComponent(const char*) override { return nullptr; }
    void DebugRequest(const char*, char* resp, uint32_t size) override {
        if (size) resp[0] = 0;
    }
    vr::DriverPose_t GetPose() override { return pose_; }

    void set_fix(const SkeletonFix& f) { fix_ = f; }
    void set_lengths(bool scale_to_hand) { scale_to_hand_ = scale_to_hand; }
    float reference_scale() const { return ref_scale_; }

    // The dashboard gesture as the system button. Over Steam Link both the Frame's and the PC's driver get it, and
    // each SteamVR toggles its own dashboard: once they disagree (one closed some other way), every gesture opens
    // one and closes the other. The Frame draws the dashboard you see, so by default only the Frame sends it.
    void set_system_button(bool on) { system_button_ = on; }
    // BFR compatibility: -1 = the gesture's own system click, 0 = held back, 1 = pressed (see RunFrame).
    void force_system(int f) { sys_force_ = f; }
    void set_bfr_out(bool out) { bfr_out_ = out; }
    void set_priorities(int tracked, int lost) {
        prio_tracked_ = tracked;
        prio_lost_ = lost;
    }

    // Live swap: setting the property again makes SteamVR reload the model.
    void set_render_model(const std::string& name) {
        if (name == render_model_) return;
        render_model_ = name;
        if (id_ == vr::k_unTrackedDeviceIndexInvalid) return;
        auto c = vr::VRProperties()->TrackedDeviceToPropertyContainer(id_);
        vr::VRProperties()->SetStringProperty(c, vr::Prop_RenderModelName_String, render_model_.c_str());
        log("%s render model -> %s", serial(), render_model_.c_str());
    }

    // Called every frame from RunFrame with the newest hand (or tracked=false).
    // `hmd`: the headset pose when the cameras saw the hand. `ts`: capture time (any clock; only differences used).
    uint32_t id() const { return id_; }
    // Where this hand's palm is in the room (no smoothing or prediction), from a packet; false if not tracked.
    static bool palm_in_room(const wire::Hand& w, const vr::TrackedDevicePose_t& hmd, Vec3& out) {
        if (!w.tracked || !hmd.bPoseIsValid) return false;
        const auto& m = hmd.mDeviceToAbsoluteTracking.m;
        Pose head{{m[0][3], m[1][3], m[2][3]}, quat_from_matrix(m)};
        HandState hs = to_hand_state(w);
        out = (head * hs.joints[static_cast<int>(Joint::Palm)].pose).position;
        return true;
    }

    // `yield`: a controller is in this hand; report the hand as not tracked and hand the role back right away.
    // `ahead`/`ahead_ts`: the tracker's look-ahead for this hand (one camera frame later), if any.
    void update(const wire::Hand* w, const vr::TrackedDevicePose_t& hmd, int64_t ts, bool yield = false,
                const wire::Hand* ahead = nullptr, int64_t ahead_ts = 0) {
        if (id_ == vr::k_unTrackedDeviceIndexInvalid) return;
        auto* in = vr::VRDriverInput();
        vr::DriverPose_t p{};
        p.qWorldFromDriverRotation = {1, 0, 0, 0};
        p.qDriverFromHeadRotation = {1, 0, 0, 0};
        p.qRotation = {1, 0, 0, 0};
        p.deviceIsConnected = true;

        bool tracked = !yield && w && w->tracked && hmd.bPoseIsValid;
        {
            // Dropout watch: log each gap over 200 ms with why the hand wasn't shown.
            auto t = std::chrono::steady_clock::now();
            const char* why = yield ? (bfr_out_ ? "stepped out (BFR compatibility)" : "controller in this hand") : !w ? "no fresh hand packets" : !w->tracked ? "tracker sent the hand as not tracked"
                                                                        : "headset pose not valid";
            if (!tracked && was_tracked_) { gap_start_ = t; gap_why_ = why; }
            if (tracked && !was_tracked_ && gap_start_ != std::chrono::steady_clock::time_point{}) {
                double ms = std::chrono::duration<double, std::milli>(t - gap_start_).count();
                if (ms > 200 && ms < 30000) log("%s dropout watch: hand hidden for %.0f ms (%s)", serial(), ms, gap_why_);
            }
            was_tracked_ = tracked;
        }
        if (tracked) {
            // Place the hand in the room with the head pose at capture time, then smooth it there: smoothing
            // head-relative data would make the hands lag behind every head turn.
            const auto& m = hmd.mDeviceToAbsoluteTracking.m;
            Pose head{{m[0][3], m[1][3], m[2][3]}, quat_from_matrix(m)};
            HandState hs = to_hand_state(*w);
            thumb_frames_from_bend(hs, thumb_axis_);  // thumb bone frames from its bend plane (SteamVR's convention)
            if (fix_.reference_lengths && scale_to_hand_) {
                // Reference proportions sized to this hand (slowly averaged: finger lengths barely change).
                float k = std::clamp(steamvr_reference_scale(hs), 0.7f, 1.3f);
                ref_scale_ = ref_scale_ <= 0 ? k : ref_scale_ + 0.02f * (k - ref_scale_);
                fix_.reference_scale = ref_scale_;
            } else {
                fix_.reference_scale = 1.0f;
            }
            Pose aim = to_pose(w->aim);
            for (auto& j : hs.joints) j.pose = head * j.pose;
            aim = head * aim;
            const HandState raw = hs;
            const Pose raw_aim = aim;
            if (smooth_) {
                smooth_meta(hs, ts);
                smooth_aim(aim, ts);
            }
            // Look-ahead: the predicted frame's motion (raw prediction against this raw frame) added to the smoothed
            // frame, so it's smoothed alike without stepping the filters with a guess.
            Sample next{};
            {   // Hand speed (smoothed frames), for how much of the look-ahead to use.
                Vec3 wp = hs.joints[static_cast<int>(Joint::Wrist)].pose.position;
                if (look_prev_ts_ && ts > look_prev_ts_ && ts - look_prev_ts_ < 200'000'000) {
                    float v = length(wp - look_prev_wrist_) / (static_cast<float>(ts - look_prev_ts_) * 1e-9f);
                    look_speed_ += 0.5f * (v - look_speed_);
                }
                if (ts != look_prev_ts_) {
                    look_prev_wrist_ = wp;
                    look_prev_ts_ = ts;
                }
            }
            float look_w = std::clamp((look_speed_ - look_still_) / (look_full_ - look_still_), 0.0f, 1.0f);
            bool use_ahead = ahead && interp_look_ && ahead_ts > ts;
            if (use_ahead) {
                HandState a = to_hand_state(*ahead);
                thumb_frames_from_bend(a, thumb_axis_);
                Pose aa = head * to_pose(ahead->aim);
                auto carry = [look_w](const Pose& from, const Pose& to, const Pose& base) {
                    Quat d = to.orientation * conjugate(from.orientation);
                    if (d.w < 0) d = {-d.w, -d.x, -d.y, -d.z};
                    d = {1 + (d.w - 1) * look_w, d.x * look_w, d.y * look_w, d.z * look_w};  // part of the turn
                    Quat q = d * base.orientation;
                    float n = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
                    if (n > 1e-6f) q = {q.w / n, q.x / n, q.y / n, q.z / n};
                    return Pose{base.position + (to.position - from.position) * look_w, q};
                };
                next.ts = ahead_ts;
                next.hs = hs;
                for (int j = 0; j < kJointCount; ++j)
                    next.hs.joints[j].pose = carry(raw.joints[j].pose, head * a.joints[j].pose, hs.joints[j].pose);
                next.aim = carry(raw_aim, aa, aim);
            }
            // Interpolation: show the hand a fixed time behind the cameras, blended between the two camera frames
            // around that moment, so it moves at an even pace every display frame. (The older prediction + glide,
            // motion = predict, was removed 2026-11-23: it left 3-5 visible copies of a moving hand.)
            interpolate(hs, aim, ts, use_ahead ? &next : nullptr);
            // The device pose: where an Index controller held in this hand would be (games built for Index place their
            // hand from it; skeleton-driven games don't mind, since the skeleton is given relative to it). The
            // dashboard's laser is Meta's pointer ray (aim) on /pose/tip while the dashboard is open or no game runs
            // (Auto: what fht_handview says SteamVR shows; without it, the dashboard's open / close events). Without
            // pose components the laser's pose was the device pose in those moments.
            const bool game_pose = shown_known_ ? !shown_dash_ && shown_game_ : !dashboard_;
            const bool index_pose = device_mode_ == DeviceMode::Index || (device_mode_ == DeviceMode::Auto && game_pose);
            // With a tip pose the device pose is always the hand's (Index-style) and the laser goes on /pose/tip:
            // Meta's pointer ray while the dashboard laser is in use, else the device pose itself (as games had it).
            // device_pose = aim keeps the older way (the laser's pose as the device pose).
            const bool laser_on_tip = tip_ok_ && device_mode_ != DeviceMode::Aim;
            const bool hand_dev = index_pose || laser_on_tip;
            const Pose dev = hand_dev ? index_device_pose(hs, fix_, index_offset_mm_, index_turn_deg_) : aim;
            if (tip_ok_) {
                const vr::HmdMatrix34_t tip = relative_matrix(dev, laser_on_tip && !index_pose ? aim : dev);
                update_pose_component(vr::VRDriverInput(), tip_, &tip, 0);
            }
            const char* why = device_mode_ != DeviceMode::Auto ? "device_pose setting"
                            : !shown_known_                    ? (dashboard_ ? "dashboard open (events)" : "dashboard closed (events)")
                            : shown_dash_                      ? "dashboard open"
                            : shown_game_                      ? "a game is running"
                                                               : "no game running";
            if (index_pose != last_index_pose_ || why != last_pose_why_) {
                log("%s %s (%s)", serial(),
                    laser_on_tip ? (index_pose ? "laser on the hand (/pose/tip = device pose)" : "laser on Meta's pointer ray (/pose/tip)")
                                 : index_pose ? "device pose: an Index controller's" : "device pose: the laser's",
                    why);
                last_index_pose_ = index_pose;
                last_pose_why_ = why;
            }
            p.vecPosition[0] = dev.position.x;
            p.vecPosition[1] = dev.position.y;
            p.vecPosition[2] = dev.position.z;
            p.qRotation = to_vr(dev.orientation);
            if (interp_vel_ > 0) {
                // The interpolated motion's own velocity (smooth across camera frames), so SteamVR carries the hand on
                // to the moment the frame is displayed, plus interp_predict_ms further (a pose that old).
                // The Index-style pose moves with the hand: the aim's velocity plus the turn about the offset between them.
                Vec3 v = hand_dev ? iv_ + cross(iw_, dev.position - aim.position) : iv_;
                const float vel[3] = {v.x, v.y, v.z}, ang[3] = {iw_.x, iw_.y, iw_.z};
                for (int c = 0; c < 3; ++c) {
                    p.vecVelocity[c] = vel[c] * interp_vel_;
                    p.vecAngularVelocity[c] = ang[c] * interp_vel_;
                }
                // Not with the look-ahead: both push the hand ahead, and together they jitter (Minty, 2026-11-25).
                int64_t nn = std::chrono::duration_cast<std::chrono::nanoseconds>(
                                 std::chrono::steady_clock::now().time_since_epoch()).count();
                bool looking = last_look_ns_ != 0 && nn - last_look_ns_ < 150'000'000;
                p.poseTimeOffset = looking ? 0.0 : -interp_predict_ms_ * 1e-3;
            }
            {   // Motion evenness (logged every 10 s): how fast the shown hand moves in each third of the time between
                // camera frames, and how often a SteamVR frame's step jumps or stalls against the one before.
                // Even motion = similar speeds and few jumps/stalls; bursty motion = fast early, slow late.
                auto tn = std::chrono::steady_clock::now();
                if (mot_have_) {
                    float dt = std::chrono::duration<float>(tn - mot_t_).count();
                    float step = distance(aim.position, mot_pos_);
                    if (dt > 0.002f && dt < 0.05f) {
                        float sp = step / dt;
                        if (sp > 0.10f) {  // moving at 10 cm/s or more
                            float ph = std::chrono::duration<float, std::milli>(tn - ease_start_).count() /
                                       std::max(gap_ms_, 1.0f);
                            int bin = std::clamp(static_cast<int>(ph * 3), 0, 3);  // 3 = after the next frame was due
                            mot_sp_[bin] += sp;
                            ++mot_n_[bin];
                            if (mot_prev_sp_ > 0.10f) {
                                if (sp > 2.0f * mot_prev_sp_) ++mot_jumps_;
                                else if (sp < 0.4f * mot_prev_sp_) ++mot_stalls_;
                            }
                        }
                        mot_prev_sp_ = sp;
                    }
                }
                mot_pos_ = aim.position;
                mot_t_ = tn;
                mot_have_ = true;
            }
            p.poseIsValid = true;
            p.result = vr::TrackingResult_Running_OK;

            for (int i = 0; i < 4; ++i) {
                send_scalar(pinch_value_[i], w->pinch[i]);
                send_bool(pinch_click_[i], (w->buttons & (1 << i)) != 0);
            }
            send_scalar(grip_value_, w->grip);
            send_bool(grip_click_, (w->buttons & wire::kGrip) != 0);
            // Passthrough (both hands' open-palm pinches; the tracker sets it on the right hand only): a 100 ms press
            // of the hand's own passthrough input, which our compositor bindings map to ToggleRoomView. (Not the
            // system button's double press, as the Frame controller does it: its first click also toggled the
            // dashboard.) Only where this driver owns the system button (system_button: the Frame), so the PC
            // leaves its own room view alone.
            bool pt = (w->buttons & wire::kPassthrough) != 0;
            auto tnow = std::chrono::steady_clock::now();
            if (pt && !last_pt_ && system_button_) {
                pt_active_ = true;
                pt_start_ = tnow;
                log("%s passthrough gesture: toggling room view", serial());
            }
            last_pt_ = pt;
            if (pt_active_ && tnow - pt_start_ >= std::chrono::milliseconds(100)) pt_active_ = false;
            send_bool(passthrough_click_, pt_active_);
            bool sys = system_button_ && (sys_force_ >= 0 ? sys_force_ == 1 : (w->buttons & wire::kSystem) != 0);
            send_bool(system_click_, sys);
            update_gestures(w->gestures);
            if (sys != last_system_) log("%s system button %s", serial(), sys ? "DOWN" : "up");
            last_system_ = sys;

            auto bones = to_steamvr_skeleton(hs, dev, fix_);
            vr::VRBoneTransform_t vb[kSteamVRBoneCount];
            for (int b = 0; b < kSteamVRBoneCount; ++b) {
                vb[b].position = {bones[b].position.x, bones[b].position.y, bones[b].position.z, 1.0f};
                vb[b].orientation = {bones[b].orientation.w, bones[b].orientation.x, bones[b].orientation.y,
                                     bones[b].orientation.z};
            }
            vr::EVRInputError e1 = in->UpdateSkeletonComponent(skeleton_, vr::VRSkeletalMotionRange_WithController, vb, kSteamVRBoneCount);
            vr::EVRInputError e2 = in->UpdateSkeletonComponent(skeleton_, vr::VRSkeletalMotionRange_WithoutController, vb, kSteamVRBoneCount);
            // Diagnostics: is SteamVR taking the finger data, and is it sane?
            ++skel_n_;
            if (e1 != vr::VRInputError_None || e2 != vr::VRInputError_None) { ++skel_err_; skel_last_err_ = e1 ? e1 : e2; }
            for (int b = 0; b < kSteamVRBoneCount; ++b) {
                const auto& q = vb[b].orientation;
                float n = q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z;
                if (!std::isfinite(n) || std::fabs(n - 1.0f) > 0.01f || !std::isfinite(vb[b].position.v[0])) { ++skel_bad_; break; }
            }
            skel_last_ = bones;
            if (debug_view_) send_debug(true, hs, bones, dev);
        } else {
            filters_ready_ = false;
            aim_meta_ready_ = false;
            meta_ready_ = false;
            mot_have_ = false;
            interp_buf_.clear();
            // thumb_axis_ is kept: the thumb's bend axis (in the hand's frame) is the same hand's after a loss, and
            // forgetting it left the glove's thumb turned wrong after every re-find until the thumb bent (Minty).
            p.poseIsValid = false;
            p.result = vr::TrackingResult_Running_OutOfRange;
            for (int i = 0; i < 4; ++i) {
                send_scalar(pinch_value_[i], 0);
                send_bool(pinch_click_[i], false);
            }
            send_scalar(grip_value_, 0);
            send_bool(grip_click_, false);
            send_bool(system_click_, false);
            send_bool(passthrough_click_, false);
            pt_active_ = false;
            if (debug_view_ && debug_was_valid_) send_debug(false, {}, {}, {});
            update_gestures(0);
        }
        // Frame controllers hold the same left/right hand roles. SteamVR routes /user/hand/* (dashboard laser,
        // clicks, system button) to the highest-priority device per hand, so claim the role while tracked.
        // A lower priority alone isn't enough: SteamVR only re-picks the device for a hand when a device connects
        // or disconnects. So while a controller is in this hand, report the device as disconnected (the controller
        // gets the role); reconnect when it's put down. A hand that is merely lost keeps its role and stays
        // connected: every role change makes SteamVR reload the input bindings of every app, and after ~185 reloads
        // it refuses the compositor's, which kills the dashboard and lasers until SteamVR restarts. Releasing on
        // every dropout got there in under 20 minutes.
        auto now = std::chrono::steady_clock::now();
        bool hold_role = !yield;
        p.deviceIsConnected = hold_role;
        int prio = hold_role ? prio_tracked_ : prio_lost_;
        if (prio != prio_current_) {
            prio_current_ = prio;
            auto c = vr::VRProperties()->TrackedDeviceToPropertyContainer(id_);
            vr::VRProperties()->SetInt32Property(c, vr::Prop_ControllerHandSelectionPriority_Int32, prio);
            ++role_changes_;
            log("%s %s the %s-hand role (priority %d%s; %d role changes so far, SteamVR breaks input after ~180)",
                serial(), hold_role ? "takes" : "gives back", side_ == Side::Left ? "left" : "right", prio,
                hold_role ? "" : ", reported disconnected", role_changes_);
        }
        pose_ = p;
        vr::VRServerDriverHost()->TrackedDevicePoseUpdated(id_, pose_, sizeof(pose_));
        if (now - last_skel_log_ > std::chrono::seconds(10)) {
            last_skel_log_ = now;
            if (skel_n_ == 0) {
                log("%s skeleton: no updates in 10 s (hand not tracked)", serial());
            } else {
                // Wrist bone (1) relative to the device pose, and the index tip (bone 10) distance from it.
                const auto& wrist = skel_last_[1];
                auto dev = chain_to_device_space(skel_last_);
                Vec3 tip = dev[10].position, wr = dev[1].position;
                log("%s skeleton: %d updates, %d refused by SteamVR (last error %d), %d with bad bones | wrist in device "
                    "frame (%+.3f %+.3f %+.3f) q(%+.2f %+.2f %+.2f %+.2f), wrist-to-index-tip %.0f mm (hand %.2f x SteamVR's), "
                    "wrist bone turned %.0f deg and moved %.0f mm to fit the palm (wrist_fit, wrist_fit_position)",
                    serial(), skel_n_, skel_err_, static_cast<int>(skel_last_err_), skel_bad_, wrist.position.x,
                    wrist.position.y, wrist.position.z, wrist.orientation.w, wrist.orientation.x, wrist.orientation.y,
                    wrist.orientation.z,
                    distance(tip, wr) * 1000, fix_.reference_scale, fix_.wrist_fit_deg, fix_.wrist_fit_mm);
                if (mot_n_[0] + mot_n_[1] + mot_n_[2] + mot_n_[3] > 0) {
                    auto avg = [&](int b) { return mot_n_[b] ? mot_sp_[b] / mot_n_[b] * 100 : 0.0f; };
                    log("%s motion (moving frames only): speed in each third after a camera frame %.0f / %.0f / %.0f cm/s, "
                        "%.0f once the next was overdue (%d frames); steps 2x the last %d, under 0.4x %d, of %d frames",
                        serial(), avg(0), avg(1), avg(2), avg(3), mot_n_[3], mot_jumps_, mot_stalls_,
                        mot_n_[0] + mot_n_[1] + mot_n_[2] + mot_n_[3]);
                }
                if (delay_n_ > 0)
                    log("%s interpolation: shown %.0f ms behind the cameras' delivery (%.0f ms lateness allowance), %d "
                        "frames carried on past a late camera frame, look-ahead used on %d%% of display frames",
                        serial(), delay_sum_ / delay_n_, late_ms_, interp_late_, look_frames_ * 100 / delay_n_);
                delay_sum_ = 0;
                delay_n_ = interp_late_ = look_frames_ = 0;
                for (int b = 0; b < 4; ++b) { mot_sp_[b] = 0; mot_n_[b] = 0; }
                mot_jumps_ = mot_stalls_ = 0;
            }
            skel_n_ = skel_err_ = skel_bad_ = 0;
        }
    }

    // Smoothing: Meta's hand pose filter (PoweredOneEuroFilterV3 on the root position, root rotation and joint
    // rotations, with its preset) and a one-euro filter on the laser.
    void set_smoothing(bool on, const MetaHandFilterPreset& p, OneEuroParams aim) {
        smooth_ = on;
        meta_root_pos_.set_params(p.root_pos);
        meta_root_rot_.set_params(p.root_rot);
        for (auto& f : meta_joint_rot_) f.set_params(p.joint_rot);
        aim_pos_.set_params(aim);
        aim_dir_.set_params(aim);
    }
    // Laser: Meta's system-pointer filter (ShellPointersUpsamplingV80) instead of the plain one-euro.
    void set_pointer_filter(bool meta, const MetaHandFilterPreset& p) {
        aim_meta_ = meta;
        aim_mpos_.set_params(p.root_pos);
        aim_mrot_.set_params(p.root_rot);
    }

    void set_max_speed(float mps) { max_speed_ = mps > 0 ? mps : 3.5f; }

    // Debug skeleton view (debug_skeleton = 1): send this hand's joints and SteamVR skeleton to fht_handview.
    void set_debug_view(bool on) {
        if (on && !debug_view_) {
            std::string err;
            debug_ok_ = debug_tx_.connect("127.0.0.1", debugview::kPort, err);
            if (!debug_ok_) log("%s: debug skeleton view: %s", serial(), err.c_str());
        }
        debug_view_ = on;
    }

    void send_debug(bool valid, const HandState& hs, const std::array<BoneTransform, kSteamVRBoneCount>& bones,
                    const Pose& device) {
        if (!debug_ok_) return;
        debugview::HandPacket pk;
        pk.side = side_ == Side::Left ? 0 : 1;
        pk.valid = valid ? 1 : 0;
        pk.steady_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                           std::chrono::steady_clock::now().time_since_epoch()).count();
        if (valid) {
            for (int j = 0; j < debugview::kJoints; ++j) {
                const Vec3& v = hs.joints[j].pose.position;
                pk.joints[j][0] = v.x; pk.joints[j][1] = v.y; pk.joints[j][2] = v.z;
            }
            auto dev = chain_to_device_space(bones);
            for (int b = 0; b < debugview::kBones; ++b) {
                Vec3 w = transform(device, dev[b].position);
                pk.bones[b][0] = w.x; pk.bones[b][1] = w.y; pk.bones[b][2] = w.z;
                Quat q = device.orientation * dev[b].orientation;
                Vec3 u = rotate(q, Vec3{0, 1, 0});
                pk.bone_up[b][0] = u.x; pk.bone_up[b][1] = u.y; pk.bone_up[b][2] = u.z;
                pk.bone_rot[b][0] = q.w; pk.bone_rot[b][1] = q.x; pk.bone_rot[b][2] = q.y; pk.bone_rot[b][3] = q.z;
            }
            for (int j = 0; j < debugview::kJoints; ++j) {
                // Same bone convention as the skeleton (the wrist and finger frame fixes), as tracked.
                Vec3 u = rotate(hs.joints[j].pose.orientation * (j == 1 ? fix_.wrist : fix_.finger), Vec3{0, 1, 0});
                pk.joint_up[j][0] = u.x; pk.joint_up[j][1] = u.y; pk.joint_up[j][2] = u.z;
            }
            pk.device[0] = device.position.x; pk.device[1] = device.position.y; pk.device[2] = device.position.z;
            pk.device[3] = device.orientation.w; pk.device[4] = device.orientation.x;
            pk.device[5] = device.orientation.y; pk.device[6] = device.orientation.z;
        }
        debug_tx_.send(&pk, sizeof(pk));
        debug_was_valid_ = valid;
    }

    enum class DeviceMode { Aim, Index, Auto };
    void set_device_pose(DeviceMode m, Vec3 offset_mm, Vec3 turn_deg) {
        device_mode_ = m;
        index_offset_mm_ = offset_mm;
        index_turn_deg_ = turn_deg;
    }
    void set_dashboard(bool open) { dashboard_ = open; }
    // From fht_handview (SteamVR's own answer): known = heard from it lately.
    void set_shown(bool known, bool dashboard, bool game) { shown_known_ = known, shown_dash_ = dashboard, shown_game_ = game; }

    void set_lookahead_blend(float ease_ms, float still_mps, float full_mps) {
        look_ease_ms_ = ease_ms;
        look_still_ = still_mps;
        look_full_ = std::max(full_mps, still_mps + 0.01f);
    }

    void set_interpolation(float delay_ms, float extrapolate_ms, float velocity, float predict_ms, bool lookahead) {
        interp_look_ = lookahead;
        interp_vel_ = velocity;
        interp_predict_ms_ = predict_ms;
        interp_delay_ms_ = delay_ms;
        interp_extra_ms_ = extrapolate_ms;
    }

    // Interpolation: keeps the last few camera frames (smoothed, in the room) with their capture times, and shows
    // the pose at (now - delay) blended between the two frames around it. Capture times come from the camera clock
    // (evenly 30 ms apart), mapped to this machine's clock by the fastest delivery seen, so late or bunched packets
    // don't change the pace. delay (auto) = the usual lateness + one camera interval, just enough that a newer
    // frame is almost always there; if one is late anyway, the motion carries on for up to interp_extra_ms.
    // `ahead`: the look-ahead frame (after the newest real one), or null. With it the hand is shown about one camera
    // interval sooner, blended from the newest real frame towards the predicted one.
    void interpolate(HandState& hs, Pose& aim, int64_t ts, const Sample* ahead = nullptr) {
        int64_t now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                          std::chrono::steady_clock::now().time_since_epoch()).count();
        // A new camera frame replaces the look-ahead shown so far: keep the old frames to see what the hand showed.
        std::deque<Sample> old_buf;
        bool new_frame = interp_buf_.empty() || ts != interp_buf_.back().ts;
        bool snap_check = new_frame && look_ease_ms_ > 0 && look_last_ok_ && !interp_buf_.empty();
        if (snap_check) old_buf = interp_buf_;
        if (new_frame) {
            if (!interp_buf_.empty() && ts < interp_buf_.back().ts) interp_buf_.clear();  // camera clock went back
            double off = static_cast<double>(now - ts) * 1e-6;  // ms: arrival minus capture (plus a clock offset)
            if (!interp_buf_.empty()) {
                double cam_gap = static_cast<double>(ts - interp_buf_.back().ts) * 1e-6;
                if (cam_gap > 5 && cam_gap < 150) {
                    gap_ms_ += 0.1f * (static_cast<float>(cam_gap) - gap_ms_);
                }
                double since = static_cast<double>(now - interp_buf_.back().arrived) * 1e-9;
                off_min_ = std::min(off_min_ + 0.5 * since, off);  // the fastest delivery, creeping up 0.5 ms/s
            } else if (!interp_clock_ok_) {
                off_min_ = off;
            }
            if (std::fabs(off - off_min_) > 500) off_min_ = off;  // clocks jumped
            interp_clock_ok_ = true;
            double late = std::min(off - off_min_, 60.0);  // a one-off hiccup mustn't push the delay up for long
            late_ms_ = std::max(late, late_ms_ + 0.02 * (late - late_ms_) - 0.05);  // follows peaks, eases down
            interp_buf_.push_back({ts, now, hs, aim});
            while (interp_buf_.size() > 4) interp_buf_.pop_front();
            ease_start_ = std::chrono::steady_clock::now();  // for the motion log's phase bins
        }
        bool look = ahead && !interp_buf_.empty() && ahead->ts > interp_buf_.back().ts &&
                    ahead->ts - interp_buf_.back().ts < 100'000'000;
        // Look-aheads arrive a moment after their real frame: in between (and for a short gap) keep the short delay
        // and carry on briefly instead of jumping back a camera interval.
        if (look) last_look_ns_ = now;
        bool look_recent = last_look_ns_ != 0 && now - last_look_ns_ < 150'000'000;
        double target = interp_delay_ms_ > 0 ? interp_delay_ms_ : late_ms_ + (look_recent ? 0.0 : gap_ms_) + 2.0;
        // Ease delay changes (a look-ahead starting or stopping moves it by a camera interval): up quickly, down
        // slowly, so the hand never jumps in time.
        if (delay_eased_ <= 0) delay_eased_ = target;
        else delay_eased_ += (target > delay_eased_ ? 0.3 : 0.05) * (target - delay_eased_);
        double delay = delay_eased_;
        delay_sum_ += delay;
        ++delay_n_;
        if (look) ++look_frames_;
        std::vector<const Sample*> seq;  // the real frames, then the look-ahead
        for (const auto& smp : interp_buf_) seq.push_back(&smp);
        if (look) seq.push_back(ahead);
        // Show time on the camera clock.
        double show = static_cast<double>(now) - (off_min_ + delay) * 1e6;
        bool late = false;
        if (!eval_at(seq, show, hs, aim, late)) {
            look_last_ok_ = false;
            return;
        }
        if (late) ++interp_late_;
        // Easing the snap: what the old frames and look-ahead would show now, against the new frames. The difference
        // (plus what's left of the last one) is added back and eased out over look_ease_ms, instead of a jump.
        if (snap_check) {
            std::vector<const Sample*> os;
            for (const auto& smp : old_buf) os.push_back(&smp);
            if (look_last_.ts > old_buf.back().ts) os.push_back(&look_last_);
            HandState ohs = hs;
            Pose oaim = aim;
            bool ol = false;
            if (eval_at(os, show, ohs, oaim, ol)) {
                apply_snap(ohs, oaim, now);  // the old view as it was shown, with its own easing
                for (int j = 0; j < kJointCount; ++j) {
                    snap_pos_[j] = ohs.joints[j].pose.position - hs.joints[j].pose.position;
                    snap_rot_[j] = ohs.joints[j].pose.orientation * conjugate(hs.joints[j].pose.orientation);
                }
                snap_aim_ = {oaim.position - aim.position, oaim.orientation * conjugate(aim.orientation)};
                snap_ns_ = now;
            }
        }
        apply_snap(hs, aim, now);
        look_last_ok_ = look;
        if (look) look_last_ = *ahead;
        velocity_at(seq, show);
    }

    // Adds what's left of the last snap correction (fading out over look_ease_ms).
    void apply_snap(HandState& hs, Pose& aim, int64_t now) const {
        if (!snap_ns_ || look_ease_ms_ <= 0) return;
        float k = std::exp(-static_cast<float>(now - snap_ns_) * 1e-6f / look_ease_ms_);
        if (k < 0.01f) return;
        auto part = [k](Quat d) {
            if (d.w < 0) d = {-d.w, -d.x, -d.y, -d.z};
            Quat r{1 + (d.w - 1) * k, d.x * k, d.y * k, d.z * k};
            float n = std::sqrt(r.w * r.w + r.x * r.x + r.y * r.y + r.z * r.z);
            return n > 1e-6f ? Quat{r.w / n, r.x / n, r.y / n, r.z / n} : Quat{1, 0, 0, 0};
        };
        for (int j = 0; j < kJointCount; ++j) {
            hs.joints[j].pose.position = hs.joints[j].pose.position + snap_pos_[j] * k;
            hs.joints[j].pose.orientation = part(snap_rot_[j]) * hs.joints[j].pose.orientation;
        }
        aim.position = aim.position + snap_aim_.position * k;
        aim.orientation = part(snap_aim_.orientation) * aim.orientation;
    }

    // The pose at `show` (camera clock) from the frames in `seq`: blended between the two around it, carried on
    // past the newest for up to interp_extrapolate_ms (`late`), or held at the first/last. False if `seq` is empty.
    bool eval_at(const std::vector<const Sample*>& seq, double show, HandState& hs, Pose& aim, bool& late) const {
        if (seq.empty()) return false;
        size_t ia = 0;
        float t = 0;
        if (!find_step(seq, show, ia, t, late)) {
            const Sample& o = show < static_cast<double>(seq.front()->ts) ? *seq.front() : *seq.back();
            hs = o.hs;
            aim = o.aim;
            return true;
        }
        const Sample* a = seq[ia];
        const Sample* b = seq[ia + 1];
        hs = b->hs;
        for (int j = 0; j < kJointCount; ++j) hs.joints[j].pose = lerp_pose(a->hs.joints[j].pose, b->hs.joints[j].pose, t);
        aim = lerp_pose(a->aim, b->aim, t);
        return true;
    }

    bool find_step(const std::vector<const Sample*>& seq, double show, size_t& ia, float& t, bool& late) const {
        late = false;
        for (size_t i = 0; i + 1 < seq.size(); ++i)
            if (static_cast<double>(seq[i]->ts) <= show && show <= static_cast<double>(seq[i + 1]->ts)) {
                ia = i;
                t = static_cast<float>((show - static_cast<double>(seq[i]->ts)) /
                                       static_cast<double>(seq[i + 1]->ts - seq[i]->ts));
                return true;
            }
        if (seq.size() >= 2 && show > static_cast<double>(seq.back()->ts)) {
            // Newest frame is late: carry on along the last step for a little while, then hold.
            ia = seq.size() - 2;
            const Sample* a = seq[ia];
            const Sample* b = seq.back();
            double over = std::min((show - static_cast<double>(b->ts)) * 1e-6, static_cast<double>(interp_extra_ms_));
            t = 1.0f + static_cast<float>(over * 1e6 / static_cast<double>(b->ts - a->ts));
            late = true;
            return true;
        }
        return false;
    }

    static Pose lerp_pose(const Pose& p, const Pose& q, float k) {
        Quat qb = q.orientation;
        if (p.orientation.w * qb.w + p.orientation.x * qb.x + p.orientation.y * qb.y + p.orientation.z * qb.z < 0)
            qb = {-qb.w, -qb.x, -qb.y, -qb.z};
        Quat r{p.orientation.w + (qb.w - p.orientation.w) * k, p.orientation.x + (qb.x - p.orientation.x) * k,
               p.orientation.y + (qb.y - p.orientation.y) * k, p.orientation.z + (qb.z - p.orientation.z) * k};
        float n = std::sqrt(r.w * r.w + r.x * r.x + r.y * r.y + r.z * r.z);
        if (n > 1e-6f) r = {r.w / n, r.x / n, r.y / n, r.z / n};
        else r = q.orientation;
        return Pose{p.position + (q.position - p.position) * k, r};
    }

    // Velocity of the shown motion at `show` (iv_, iw_), for SteamVR's carry-on.
    void velocity_at(const std::vector<const Sample*>& seq, double show) {
        iv_ = iw_ = {};
        size_t ia = 0;
        float t = 0;
        bool late = false;
        if (!find_step(seq, show, ia, t, late)) return;
        // Velocity of the shown motion: this step's, blended in from the previous step's over the step, so it doesn't
        // jump at each camera frame (a jump would make SteamVR's carry-on step too). Capped like Meta's preset.
        auto step_vel = [&](size_t i, Vec3& v, Vec3& w) {
            const Sample& p0 = *seq[i];
            const Sample& p1 = *seq[i + 1];
            float dt = static_cast<float>(p1.ts - p0.ts) * 1e-9f;
            if (dt <= 1e-4f) return;
            v = (p1.aim.position - p0.aim.position) * (1.0f / dt);
            Quat d = p1.aim.orientation * conjugate(p0.aim.orientation);
            if (d.w < 0) d = {-d.w, -d.x, -d.y, -d.z};
            float sn = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
            if (sn > 1e-6f) {
                float ang = 2.0f * std::atan2(sn, d.w);
                w = Vec3{d.x, d.y, d.z} * (ang / sn / dt);
            }
        };
        Vec3 vc{}, wc{}, vp{}, wp{};
        step_vel(ia, vc, wc);
        if (ia > 0) step_vel(ia - 1, vp, wp);
        else vp = vc, wp = wc;
        float k = std::clamp(t, 0.0f, 1.0f);
        iv_ = vp + (vc - vp) * k;
        iw_ = wp + (wc - wp) * k;
        float sp = length(iv_);
        if (sp > max_speed_) iv_ = iv_ * (max_speed_ / sp);
        if (t > 1.0f) iv_ = iw_ = {};  // already carrying on past a late frame: don't add more
    }
private:
    // Meta's way: filter the wrist position, the wrist rotation and every joint's rotation (relative to the wrist)
    // with the powered one-euro filter, then rebuild each finger from its filtered rotations and its own bone
    // lengths. Finger jitter is smoothed as rotation, like the Quest; knuckle bases stay where the tracker put them.
    void smooth_meta(HandState& hs, int64_t ts) {
        if (!meta_ready_) {
            meta_root_pos_.reset();
            meta_root_rot_.reset();
            for (auto& f : meta_joint_rot_) f.reset();
            meta_ready_ = true;
        }
        const Pose wrist = hs.joints[static_cast<int>(Joint::Wrist)].pose;
        const Quat inv = conjugate(wrist.orientation);
        std::array<Vec3, kJointCount> lp;
        std::array<Quat, kJointCount> lq;
        for (int j = 0; j < kJointCount; ++j) {
            lp[j] = rotate(inv, hs.joints[j].pose.position - wrist.position);
            lq[j] = inv * hs.joints[j].pose.orientation;
            if (j != static_cast<int>(Joint::Wrist)) lq[j] = meta_joint_rot_[j].filter(lq[j], ts);
        }
        rebuild_chains(lp, lq);
        Vec3 wp = meta_root_pos_.filter(wrist.position, ts);
        Quat wq = meta_root_rot_.filter(wrist.orientation, ts);
        lq[static_cast<int>(Joint::Wrist)] = {};
        for (int j = 0; j < kJointCount; ++j) hs.joints[j].pose = {wp + rotate(wq, lp[j]), wq * lq[j]};
    }

    // Finger chains from wrist-relative joint rotations: each joint sits one (tracked) bone length along its parent's
    // -Z. Knuckle bases stay where they are. Bone lengths are measured before anything moves.
    static void rebuild_chains(std::array<Vec3, kJointCount>& lp, const std::array<Quat, kJointCount>& lq) {
        auto chain = [&](Joint first, int count) {
            int a = static_cast<int>(first);
            float len[5];
            for (int k = 1; k < count; ++k) len[k] = length(lp[a + k] - lp[a + k - 1]);
            for (int k = 1; k < count; ++k) lp[a + k] = lp[a + k - 1] + rotate(lq[a + k - 1], Vec3{0, 0, -len[k]});
        };
        chain(Joint::ThumbMetacarpal, 4);
        for (Joint f : {Joint::IndexMetacarpal, Joint::MiddleMetacarpal, Joint::RingMetacarpal, Joint::LittleMetacarpal})
            chain(f, 5);
    }

    // One-euro on the laser (origin and direction, room space).
    void smooth_aim(Pose& aim, int64_t ts) {
        if (!filters_ready_) {
            aim_pos_.reset();
            aim_dir_.reset();
            filters_ready_ = true;
        }
        if (aim_meta_) {
            if (!aim_meta_ready_) {
                aim_mpos_.reset();
                aim_mrot_.reset();
                aim_meta_ready_ = true;
            }
            aim = {aim_mpos_.filter(aim.position, ts), aim_mrot_.filter(aim.orientation, ts)};
            return;
        }
        Vec3 dir = rotate(aim.orientation, {0, 0, -1});
        Vec3 o = aim_pos_.filter(aim.position, ts);
        dir = normalize(aim_dir_.filter(dir, ts), dir);
        aim = {o, look_rotation(dir, {0, 1, 0})};
    }

    static Quat quat_from_matrix(const float m[3][4]) {
        float tr = m[0][0] + m[1][1] + m[2][2];
        Quat q;
        if (tr > 0) {
            float s = std::sqrt(tr + 1.0f) * 2;
            q = {0.25f * s, (m[2][1] - m[1][2]) / s, (m[0][2] - m[2][0]) / s, (m[1][0] - m[0][1]) / s};
        } else if (m[0][0] > m[1][1] && m[0][0] > m[2][2]) {
            float s = std::sqrt(1.0f + m[0][0] - m[1][1] - m[2][2]) * 2;
            q = {(m[2][1] - m[1][2]) / s, 0.25f * s, (m[0][1] + m[1][0]) / s, (m[0][2] + m[2][0]) / s};
        } else if (m[1][1] > m[2][2]) {
            float s = std::sqrt(1.0f + m[1][1] - m[0][0] - m[2][2]) * 2;
            q = {(m[0][2] - m[2][0]) / s, (m[0][1] + m[1][0]) / s, 0.25f * s, (m[1][2] + m[2][1]) / s};
        } else {
            float s = std::sqrt(1.0f + m[2][2] - m[0][0] - m[1][1]) * 2;
            q = {(m[1][0] - m[0][1]) / s, (m[0][2] + m[2][0]) / s, (m[1][2] + m[2][1]) / s, 0.25f * s};
        }
        return q;
    }

    int skel_n_ = 0, skel_err_ = 0, skel_bad_ = 0;
    vr::EVRInputError skel_last_err_ = vr::VRInputError_None;
    std::array<BoneTransform, kSteamVRBoneCount> skel_last_{};
    std::chrono::steady_clock::time_point last_skel_log_{};
    Side side_;
    std::string profile_;  // "plain" or "remapped" (see Activate)
    uint32_t id_ = vr::k_unTrackedDeviceIndexInvalid;
    vr::DriverPose_t pose_{};
    SkeletonFix fix_;
    DeviceMode device_mode_ = DeviceMode::Auto;
    Vec3 index_offset_mm_{0, 0, 0}, index_turn_deg_{0, 0, 0};
    // dashboard_: from SteamVR's open / close events, used when fht_handview isn't running. It starts open: at the
    // start no game runs, and the Index pose's tilt aims the laser up (it missed an open dashboard at the start).
    bool dashboard_ = true, last_index_pose_ = false;
    bool shown_known_ = false, shown_dash_ = false, shown_game_ = false;
    std::string last_pose_why_;
    std::string render_model_ = "{fht}fht_hand_invisible";
    bool last_system_ = false, system_button_ = true, bfr_out_ = false;
    int sys_force_ = -1;
    vr::VRInputComponentHandle_t tip_ = vr::k_ulInvalidInputComponentHandle;  // /pose/tip: the laser
    bool tip_ok_ = false;
    bool last_pt_ = false, pt_active_ = false;  // passthrough press (in update)
    std::chrono::steady_clock::time_point pt_start_{};
    int prio_tracked_ = 1000, prio_lost_ = -1000, prio_current_ = 0x7fffffff;
    int role_changes_ = 0;
    bool scale_to_hand_ = true;
    ThumbAxis thumb_axis_;
    float ref_scale_ = 0;
    bool smooth_ = true, filters_ready_ = false;
    OneEuroVec3 aim_pos_, aim_dir_;
    bool meta_ready_ = false;
    bool interp_clock_ok_ = false;
    float interp_delay_ms_ = 0, interp_extra_ms_ = 20, interp_vel_ = 1, interp_predict_ms_ = 0;
    bool interp_look_ = true;       // use the tracker's look-aheads (interp_lookahead)
    // Look-ahead blending: how much of the prediction to use by hand speed (none when still: a still hand has no lag
    // to hide, only the prediction's noise), and easing the step when the real frame replaces the prediction.
    float max_speed_ = 3.5f;
    bool debug_view_ = false, debug_ok_ = false, debug_was_valid_ = false;
    UdpSocket debug_tx_;        // cap on the shown hand's velocity (max_hand_speed_mps; Meta's preset value)
    float look_ease_ms_ = 30, look_still_ = 0.05f, look_full_ = 0.20f;
    float look_speed_ = 0;          // smoothed wrist speed of the real (smoothed) frames, m/s
    Vec3 look_prev_wrist_{};
    int64_t look_prev_ts_ = 0;
    Sample look_last_{};            // the look-ahead last used (to see what the hand showed before a new frame)
    bool look_last_ok_ = false;
    std::array<Vec3, kJointCount> snap_pos_{};  // what a new frame moved each joint by (eased out)
    std::array<Quat, kJointCount> snap_rot_{};
    Pose snap_aim_{};
    int64_t snap_ns_ = 0;
    double delay_eased_ = 0;        // the delay actually used (eased towards the target)
    int64_t last_look_ns_ = 0;      // when a look-ahead was last usable
    int look_frames_ = 0;           // display frames that used a look-ahead (for the log)
    Vec3 iv_{}, iw_{};  // velocity of the shown (interpolated) aim pose, m/s and rad/s
    std::deque<Sample> interp_buf_;
    double off_min_ = 0, late_ms_ = 0, delay_sum_ = 0;
    int delay_n_ = 0, interp_late_ = 0;
    float gap_ms_ = 33;
    // Motion evenness check (see update()).
    bool mot_have_ = false;
    Vec3 mot_pos_{};
    std::chrono::steady_clock::time_point mot_t_{};
    float mot_prev_sp_ = 0, mot_sp_[4] = {};
    int mot_n_[4] = {}, mot_jumps_ = 0, mot_stalls_ = 0;
    std::chrono::steady_clock::time_point ease_start_{};  // last new camera frame (motion log phase bins)
    bool aim_meta_ = true, aim_meta_ready_ = false;
    PoweredOneEuroVec3 aim_mpos_;
    PoweredOneEuroQuat aim_mrot_;
    PoweredOneEuroVec3 meta_root_pos_;
    PoweredOneEuroQuat meta_root_rot_;
    std::array<PoweredOneEuroQuat, kJointCount> meta_joint_rot_;
    bool was_tracked_ = false;
    std::chrono::steady_clock::time_point gap_start_{};
    const char* gap_why_ = "";
    vr::VRInputComponentHandle_t pinch_value_[4]{}, pinch_click_[4]{};
    vr::VRInputComponentHandle_t grip_value_{}, grip_click_{}, system_click_{}, passthrough_click_{}, skeleton_{};
    vr::VRInputComponentHandle_t tap_click_{}, swipe_x_{}, swipe_y_{}, swipe_click_{}, swipe_touch_{};
    uint8_t last_gestures_ = 0;
    // Inputs go to SteamVR only when they change (SteamVR keeps the last value). Steam Link on the Frame logs a
    // line for every input update of a device type it can't forward ("Unsupported Prop_ControllerType_String"):
    // re-sending all ~19 inputs per camera frame made ~1150 lines a second, which rolled vrlink.txt over within
    // a minute and broke apps that read it (Babble's Steam Link detection, 2026-12-02).
    std::unordered_map<vr::VRInputComponentHandle_t, float> sent_;
    // Analog values (pinch strengths, grip) wobble a little every frame: skip steps under 2%, but always send
    // 0 and 1 so a full press or release is never held back.
    void send_scalar(vr::VRInputComponentHandle_t h, float v) {
        auto it = sent_.find(h);
        if (it != sent_.end() && (it->second == v || (std::fabs(v - it->second) < 0.02f && v > 0.0f && v < 1.0f)))
            return;
        sent_[h] = v;
        vr::VRDriverInput()->UpdateScalarComponent(h, v, 0);
    }
    void send_bool(vr::VRInputComponentHandle_t h, bool b) {
        float v = b ? 1.0f : 0.0f;
        auto it = sent_.find(h);
        if (it != sent_.end() && it->second == v) return;
        sent_[h] = v;
        vr::VRDriverInput()->UpdateBooleanComponent(h, b, 0);
    }
    float swipe_accel_s_ = 0, swipe_accel_start_ = 0.4f;
    std::chrono::steady_clock::time_point swipe_since_{};
public:
    void set_swipe_accel(float s, float start) {
        swipe_accel_s_ = s;
        swipe_accel_start_ = std::clamp(start, 0.0f, 1.0f);
    }
private:
    void update_gestures(uint8_t g) {
        float x = (g & wire::kSwipeRight) ? 1.0f : (g & wire::kSwipeLeft) ? -1.0f : 0.0f;
        float y = (g & wire::kSwipeUp) ? 1.0f : (g & wire::kSwipeDown) ? -1.0f : 0.0f;
        // Optional scroll acceleration (swipe_accel_s, off by default): the stick starts at swipe_accel_start and
        // reaches full over swipe_accel_s while a swipe is held (VrShell has accelerated scrolling).
        uint8_t dir = g & (wire::kSwipeUp | wire::kSwipeDown | wire::kSwipeLeft | wire::kSwipeRight);
        auto now = std::chrono::steady_clock::now();
        if (dir != (last_gestures_ & (wire::kSwipeUp | wire::kSwipeDown | wire::kSwipeLeft | wire::kSwipeRight)))
            swipe_since_ = now;
        if (dir && swipe_accel_s_ > 0) {
            float k = std::min(1.0f, std::chrono::duration<float>(now - swipe_since_).count() / swipe_accel_s_);
            float v = swipe_accel_start_ + (1.0f - swipe_accel_start_) * k;
            x *= v;
            y *= v;
        }
        send_bool(tap_click_, (g & wire::kThumbTap) != 0);
        send_scalar(swipe_x_, x);
        send_scalar(swipe_y_, y);
        bool point = (g & wire::kIndexPoint) != 0;
        send_bool(swipe_click_, point);
        send_bool(swipe_touch_, point);
        uint8_t fresh = g & ~last_gestures_ & ~wire::kIndexPoint;
        if (fresh)
            log("%s microgesture:%s%s%s%s%s", serial(), (fresh & wire::kThumbTap) ? " tap (a)" : "",
                (fresh & wire::kSwipeUp) ? " stick up" : "", (fresh & wire::kSwipeDown) ? " stick down" : "",
                (fresh & wire::kSwipeLeft) ? " stick left" : "", (fresh & wire::kSwipeRight) ? " stick right" : "");
        last_gestures_ = g;
    }
};


// ------------------------------------------------------------------ ABI shim for non-MSVC builds
// SteamVR is built with MSVC. GCC/Clang "windows-gnu" builds use the Itanium C++ ABI, which passes the hidden
// struct-return pointer of a member function in a different register (RCX) from MSVC (RDX). The only call
// affected is ITrackedDeviceServerDriver::GetPose(), which returns DriverPose_t by value. So for non-MSVC builds
// SteamVR gets an object with a hand-built vtable of free functions: on Windows x64 a free function taking `self`
// first has exactly MSVC's member-function calling convention (this in RCX, return pointer in RDX).
#if defined(_WIN32) && !defined(_MSC_VER)
#define FHT_ABI_SHIM 1
struct DeviceShim {
    const void* const* vtbl;
    HandDevice* impl;
};
vr::EVRInitError shim_activate(DeviceShim* s, uint32_t id) { return s->impl->Activate(id); }
void shim_deactivate(DeviceShim* s) { s->impl->Deactivate(); }
void shim_standby(DeviceShim* s) { s->impl->EnterStandby(); }
void* shim_component(DeviceShim* s, const char* n) { return s->impl->GetComponent(n); }
void shim_debug(DeviceShim* s, const char* r, char* b, uint32_t n) { s->impl->DebugRequest(r, b, n); }
vr::DriverPose_t* shim_pose(DeviceShim* s, vr::DriverPose_t* out) {
    *out = s->impl->GetPose();
    return out;
}
// Same order as ITrackedDeviceServerDriver's declarations.
const void* const kShimVtbl[] = {reinterpret_cast<const void*>(&shim_activate),
                                 reinterpret_cast<const void*>(&shim_deactivate),
                                 reinterpret_cast<const void*>(&shim_standby),
                                 reinterpret_cast<const void*>(&shim_component),
                                 reinterpret_cast<const void*>(&shim_debug),
                                 reinterpret_cast<const void*>(&shim_pose)};
#endif

// ------------------------------------------------------------------ Provider

class Provider : public vr::IServerTrackedDeviceProvider {
public:
    vr::EVRInitError Init(vr::IVRDriverContext* ctx) override {
        VR_INIT_SERVER_DRIVER_CONTEXT(ctx);
        load_settings(true);
        if (!enabled_) {
            log("disabled in %s", settings_path().string().c_str());
            return vr::VRInitError_None;
        }
        std::string err;
        if (!sock_.bind(port_, err)) {
            log("%s", err.c_str());
            return vr::VRInitError_Driver_Failed;
        }
        const char* default_profile = "remapped";
        std::string profile = cfg_.get_string("input_profile", default_profile);
        if (profile != "plain" && profile != "remapped") {
            log("input_profile \"%s\" isn't plain or remapped: using %s", profile.c_str(), default_profile);
            profile = default_profile;
        }
        for (int s = 0; s < 2; ++s) {
            hands_[s] = std::make_unique<HandDevice>(s ? Side::Right : Side::Left, profile);
            vr::ITrackedDeviceServerDriver* dev = hands_[s].get();
#ifdef FHT_ABI_SHIM
            shims_[s] = {kShimVtbl, hands_[s].get()};
            dev = reinterpret_cast<vr::ITrackedDeviceServerDriver*>(&shims_[s]);
#endif
            vr::VRServerDriverHost()->TrackedDeviceAdded(hands_[s]->serial(), vr::TrackedDeviceClass_Controller, dev);
        }
        apply_hand_settings();
        running_ = true;
        rx_ = std::thread([this] { receive_loop(); });
        log("listening on UDP %u", static_cast<unsigned>(port_));
        return vr::VRInitError_None;
    }

    void Cleanup() override {
#ifndef _WIN32
        if (handview_pid_ > 0) kill(handview_pid_, SIGTERM);  // it also quits by itself when SteamVR does
#endif
        running_ = false;
        sock_.close();
        if (rx_.joinable()) rx_.join();
        VR_CLEANUP_SERVER_DRIVER_CONTEXT();
    }

    const char* const* GetInterfaceVersions() override { return vr::k_InterfaceVersions; }
    bool ShouldBlockStandbyMode() override { return false; }
    void EnterStandby() override {}
    void LeaveStandby() override {}

    void RunFrame() override {
        if (!running_) return;
        auto now = std::chrono::steady_clock::now();
        if (last_run_ != std::chrono::steady_clock::time_point{})
            pace_run_.add(std::chrono::duration<double, std::milli>(now - last_run_).count());
        last_run_ = now;
        if (now - last_settings_check_ > std::chrono::seconds(1)) {
            last_settings_check_ = now;
            if (cfg_.reload_if_changed()) {
                handview_fails_ = 0;  // a driver.txt change tries fht_handview again
                load_settings(false);
                apply_hand_settings();
            }
            // Settings nothing here reads: usually a typo, or a tracker setting (handtracking.conf) put in driver.txt.
            // Checked from 10 s in, once the hands exist and have read theirs; each problem is logged once.
            if (now - started_ > std::chrono::seconds(10)) {
                std::string file = settings_path().string();
                for (const auto& k : cfg_.unreported_unknown_keys())
                    log("settings: \"%s\" in %s isn't a driver setting, so it does nothing (typo? tracker settings "
                        "like umetrack_* go in the Frame's handtracking.conf)", k.c_str(), file.c_str());
                for (const auto& w : cfg_.unreported_warnings()) log("settings: %s: %s", file.c_str(), w.c_str());
            }
            manage_handview(now);
        }
        // The dashboard opening and closing (the laser's pose is used while it's open; see device_pose).
        for (vr::VREvent_t ev; vr::VRServerDriverHost()->PollNextEvent(&ev, sizeof(ev));) {
            if (ev.eventType == vr::VREvent_DashboardActivated || ev.eventType == vr::VREvent_DashboardDeactivated) {
                bool open = ev.eventType == vr::VREvent_DashboardActivated;
                log("dashboard %s", open ? "opened" : "closed");
                ev_dash_ = open;
                for (auto& h : hands_)
                    if (h) h->set_dashboard(open);
            }
        }
        poll_shown(now);
        wire::Packet pkt, ahead;
        bool fresh, have_ahead;
        std::chrono::steady_clock::time_point received_at;
        {
            std::lock_guard<std::mutex> l(inbox_.m);
            pkt = inbox_.packet;
            received_at = inbox_.received;
            fresh = inbox_.have && now - inbox_.received < std::chrono::milliseconds(stale_ms_);
            // A look-ahead only goes with the real packet it was made from (same sequence).
            have_ahead = fresh && inbox_.have_ahead && inbox_.ahead.sequence == pkt.sequence;
            if (have_ahead) ahead = inbox_.ahead;
        }
        // How old is this hand data? Its timestamp is the camera exposure (Frame's CLOCK_MONOTONIC). On the Frame
        // that's our clock too; on the PC it isn't, so use the time since it arrived plus the Frame's
        // camera-to-packet time (fht-trackerd logs it; assumed_frame_latency_ms).
        double age_s = 0;
        if (fresh) {
            if (pkt.sequence != pace_seq_) {  // choppiness check: a new packet
                pace_seq_ = pkt.sequence;
                if (pace_rx_ != std::chrono::steady_clock::time_point{}) {
                    pace_arrive_.add(std::chrono::duration<double, std::milli>(received_at - pace_rx_).count());
                    pace_capture_.add((pkt.timestamp_ns - pace_ts_) * 1e-6);
                }
                pace_rx_ = received_at;
                pace_ts_ = pkt.timestamp_ns;
            }
            int64_t now_ns = steady_ns(now);
            int64_t raw = now_ns - pkt.timestamp_ns;
            if (raw > 0 && raw < 1'000'000'000) {
                age_s = raw * 1e-9;  // same clock (driver on the Frame)
            } else {
                // Different clocks (PC over Steam Link). Arrival minus capture time = clock offset + this packet's
                // delay. Its smallest value over the last few seconds is the offset plus the quickest delivery, so
                // how far a packet is above it is how late the network made it. Counting that keeps the head pose
                // we attach the hand to at the real capture time; using arrival alone shakes the hands on head turns.
                int64_t since_rx = now_ns - steady_ns(received_at);
                int64_t d = steady_ns(received_at) - pkt.timestamp_ns;
                if (pkt.sequence != last_seq_) {
                    last_seq_ = pkt.sequence;
                    constexpr int64_t kBlock = 3'000'000'000;
                    if (!net_have_ || now_ns - net_block_start_ > 2 * kBlock || std::llabs(d - net_min_) > 1'000'000'000) {
                        net_have_ = true;
                        net_cur_ = net_prev_ = net_min_ = d;
                        net_block_start_ = now_ns;
                    } else {
                        if (now_ns - net_block_start_ > kBlock) {
                            net_prev_ = net_cur_;
                            net_cur_ = d;
                            net_block_start_ = now_ns;
                        }
                        net_cur_ = std::min(net_cur_, d);
                        net_min_ = std::min(net_cur_, net_prev_);
                    }
                    double late = std::max<int64_t>(0, d - net_min_) * 1e-9;
                    late_sum_ += late;
                    late_max_ = std::max(late_max_, late);
                    ++late_n_;
                }
                double late = net_have_ ? std::max<int64_t>(0, d - net_min_) * 1e-9 : 0;
                age_s = (since_rx * 1e-9) + late + assumed_capture_to_send_s_;
            }
            age_s = std::min(age_s, 0.25);
            age_sum_ += age_s;
            age_max_ = std::max(age_max_, age_s);
            ++age_n_;
        }
        if (head_port_ > 0 && now - last_head_log_ > std::chrono::seconds(10)) {
            uint32_t to = hand_sender_.load();
            log("head poses sent to fht-trackerd at %u.%u.%u.%u:%u: %u valid, %u invalid (headset not tracking)",
                to ? to >> 24 : 127, to ? (to >> 16) & 255 : 0, to ? (to >> 8) & 255 : 0, to ? to & 255 : 1,
                static_cast<unsigned>(head_port_), head_sent_, head_invalid_);
            head_sent_ = head_invalid_ = 0;
            last_head_log_ = now;
        }
        if (now - last_age_log_ > std::chrono::seconds(10) && age_n_ > 0) {
            log("hand data age when used: %.0f ms avg, %.0f ms max (camera exposure -> SteamVR)%s; head turned %.1f deg avg, "
                "%.1f max between capture and use", age_sum_ / age_n_ * 1000, age_max_ * 1000,
                head_at_capture_ ? "; hands attached to the head pose at capture" : "", turn_sum_ / age_n_, turn_max_);
            {
                std::string ar = pace_arrive_.take(), ca = pace_capture_.take(), ru = pace_run_.take();
                if (!ar.empty())
                    log("pacing: hand packets arrive every %s; their camera captures every %s; SteamVR frames every %s",
                        ar.c_str(), ca.c_str(), ru.c_str());
            }
            if (late_n_ > 0)
                log("network: hand packets arrive %.1f ms late on average, %.0f ms worst (vs the quickest; now counted in the age)",
                    late_sum_ / late_n_ * 1000, late_max_ * 1000);
            late_sum_ = late_max_ = 0;
            late_n_ = 0;
            age_sum_ = age_max_ = turn_sum_ = turn_max_ = 0;
            age_n_ = 0;
            last_age_log_ = now;
        }
        // Attach the hands to where the head was when the cameras saw them, so turning your head doesn't drag
        // them along until the next frame arrives.
        vr::TrackedDevicePose_t hmd_now{};
        vr::VRServerDriverHost()->GetRawTrackedDevicePoses(0, &hmd_now, 1);
        head_history_.add(now, hmd_now);
        // PC: announce this driver on the local network every 2 s, so the Frame's tracker finds the PC by itself
        // (pc_host = auto there). Broadcast to every network this PC is on (its /24) plus the general broadcast.
        if (!on_frame_ && head_port_ > 0 && now - last_hello_ > std::chrono::seconds(2)) {
            last_hello_ = now;
            if (hello_ips_.empty() || now - hello_ips_at_ > std::chrono::seconds(60)) {
                hello_ips_ = UdpSocket::local_ipv4();
                hello_ips_at_ = now;
            }
            wire::Hello hi{wire::kHelloMagic, 1, sizeof(wire::Hello)};
            head_tx_.send_to(&hi, sizeof(hi), 0xFFFFFFFFu, head_port_);
            for (uint32_t ip : hello_ips_) head_tx_.send_to(&hi, sizeof(hi), ip | 0xFFu, head_port_);
            if (!hello_logged_) {
                hello_logged_ = true;
                std::string ips;
                for (uint32_t ip : hello_ips_)
                    ips += " " + std::to_string(ip >> 24) + "." + std::to_string((ip >> 16) & 255) + "." +
                           std::to_string((ip >> 8) & 255) + ".255";
                log("announcing this PC to the Frame every 2 s (UDP %u, broadcast:%s)", static_cast<unsigned>(head_port_),
                    ips.empty() ? " 255.255.255.255 only" : ips.c_str());
            }
        }
        if (head_port_ > 0) {
            wire::HeadPose hp{};
            hp.magic = wire::kHeadMagic;
            hp.version = 2;
            hp.size = sizeof(hp);
            hp.timestamp_ns = steady_ns(now);
            hp.valid = hmd_now.bPoseIsValid ? 1 : 0;
            // Our own controller detection only (never the relayed flag, or it would hold itself on).
            hp.controller_held = static_cast<uint8_t>((own_held_[0] ? 1 : 0) | (own_held_[1] ? 2 : 0));
            for (int k = 0; k < 2; ++k)  // resting in the hand: the tracker looks for that hand to tell if it's put down
                if (own_held_[k] && held_[k].looking()) hp.controller_held |= static_cast<uint8_t>(1 << (wire::kHeldLookShift + k));
            // PC: which hands have a controller here (Steam Link's copies), so the Frame's driver knows when it may
            // let its own hands take those roles on the Frame without Steam Link building a PC device from them.
            if (!on_frame_)
                for (int k = 0; k < 2; ++k)
                    if (ctl_[k] != vr::k_unTrackedDeviceIndexInvalid) hp.pc_controllers |= static_cast<uint8_t>(1 << k);
            // Where the controllers are, so the tracker can ignore finds of the hand holding one.
            for (int k = 0; k < 2; ++k)
                if (ctl_have_[k]) {
                    hp.controller_pos_valid |= static_cast<uint8_t>(1 << k);
                    hp.controller_pos[k][0] = ctl_room_[k].x;
                    hp.controller_pos[k][1] = ctl_room_[k].y;
                    hp.controller_pos[k][2] = ctl_room_[k].z;
                }
            ++(hp.valid ? head_sent_ : head_invalid_);
            const auto& hm = hmd_now.mDeviceToAbsoluteTracking.m;
            Quat hq = HeadHistory::quat_of(hm);
            hp.pose = {hm[0][3], hm[1][3], hm[2][3], hq.w, hq.x, hq.y, hq.z};
            // Back to whoever sends us hands: fht-trackerd on the Frame, over Steam Link or on this machine.
            uint32_t to = hand_sender_.load();
            if (!head_tx_.send_to(&hp, sizeof(hp), to ? to : 0x7F000001u, head_port_) && !head_err_logged_) {
                head_err_logged_ = true;
                log("head pose feed: can't send to the Frame");
            }
            if (to && to != head_dest_logged_) {
                head_dest_logged_ = to;
                log("sending head poses to %u.%u.%u.%u:%u (for room-space tracking)", to >> 24, (to >> 16) & 255,
                    (to >> 8) & 255, to & 255, static_cast<unsigned>(head_port_));
            }
        }
        vr::TrackedDevicePose_t hmd = hmd_now;
        if (fresh && head_at_capture_) {
            auto when = now - std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(age_s));
            if (head_history_.at(when, hmd)) {
                // How far the head turned between capture and now: what the hands would have been dragged by.
                Quat a = HeadHistory::quat_of(hmd.mDeviceToAbsoluteTracking.m), b = HeadHistory::quat_of(hmd_now.mDeviceToAbsoluteTracking.m);
                float d = std::fabs(a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z);
                float deg = 2.0f * std::acos(std::min(1.0f, d)) * 57.2958f;
                turn_sum_ += deg;
                turn_max_ = std::max(turn_max_, static_cast<double>(deg));
            } else {
                hmd = hmd_now;
            }
        }
        if (fresh && (pkt.flags & wire::kRoomSpace) && use_room_space_) {
            // The Frame already placed the hands in the room with its head pose at capture (the PC shares its
            // tracking space): use them as they are, as if the head sat at the room's origin.
            hmd = hmd_now;
            auto& m = hmd.mDeviceToAbsoluteTracking.m;
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 4; ++c) m[r][c] = (r == c) ? 1.0f : 0.0f;
            if (!room_space_logged_) {
                room_space_logged_ = true;
                log("hands arrive already placed in the room by the Frame (no head-pose matching needed)");
            }
        }
        bool yield[2] = {false, false};
        if (fresh) last_fresh_ = now;
        if (controllers_with_hands_) {
            controllers_in_hands(now, fresh ? &pkt : nullptr, hmd, yield);
            // Hands from another machine (the PC, fed by the Frame): the controllers here are Steam Link's copies,
            // which stop updating once the Frame's hand takes its role back, so they look "held" right where the
            // hand put them down. The Frame sees the real ones and reports them, so trust only that (unless
            // pc_detect_controllers = 1, for controllers connected to the PC itself).
            uint32_t sender = hand_sender_.load();
            bool remote_hands = sender != 0 && (sender >> 24) != 127;
            for (int s = 0; s < 2; ++s) {
                if (remote_hands && !pc_detect_controllers_) yield[s] = false;
                own_held_[s] = yield[s];
                // Over Steam Link the PC can't see the Frame controllers; the Frame's driver tells us via the tracker.
                bool relayed = fresh && (pkt.hands[s].flags & wire::kControllerHeld) != 0;
                yield[s] = yield[s] || relayed;
            }
        }
        // Frame, streaming to a PC: Steam Link builds each PC controller once, from whatever holds that hand's role
        // on the Frame when it looks, and refuses our hands; the side is then dead on the PC for the session (a
        // tester's controllers, 2026-11-30 and 12-01). streaming_hands = frame (default since 2026-12-02): the
        // Frame's hands take roles as usual (the Frame's windows by hand), and a controller turned on after the
        // stream started won't reach the PC. streaming_hands = controllers: our hand stays out of a role until the
        // PC has that side's controller. Hands still work in games and the PC's dashboard (the PC's own hands); only
        // the Frame's own windows (UmeFrame) need a controller meanwhile.
        // streaming_hands = frame also keeps the hands out for the first stream_start_ms of a stream (unless the PC
        // already has that controller): controllers that are on then reach the PC even if the hands were tracked,
        // and the hands come back as soon as the PC has them. Without it, a tracked hand at stream start meant that
        // side's controller never reached the PC, though it had been on all along (Minty, 2026-12-03).
        bool streaming = on_frame_ && fresh && (pkt.flags & wire::kPcStreaming) != 0;
        if (on_frame_ && fresh) {
            if (streaming && !stream_on_) stream_since_ = now;
            stream_on_ = streaming;
        }
        bool start_grace = stream_on_ && now - stream_since_ < std::chrono::milliseconds(stream_start_ms_);
        bool kept_out[2] = {false, false};
        for (int s = 0; s < 2; ++s) {
            bool pc_has = streaming && (pkt.hands[s].flags & wire::kPcHasController) != 0;
            bool keep_out = streaming && !pc_has && (streaming_controllers_first_ || start_grace);
            if (keep_out && !yield[s]) kept_out[s] = true;
            if (keep_out) yield[s] = true;
            int state = !streaming ? 0 : pc_has ? 1 : keep_out ? (streaming_controllers_first_ ? 2 : 4) : 3;
            if (state != stream_state_[s]) {
                const char* side = s ? "right" : "left";
                if (state == 1)
                    log("streaming: the PC has the %s controller, so the %s hand can take its role on the Frame", side, side);
                else if (state == 2)
                    log("streaming: the %s hand stays out of its role on the Frame until the PC has the %s controller "
                        "(streaming_hands = controllers)", side, side);
                else if (state == 4)
                    log("streaming started: the %s hand stays out of its role on the Frame for up to %d ms, so a %s "
                        "controller that's on reaches the PC", side, stream_start_ms_, side);
                else if (state == 3)
                    log("streaming: the %s hand takes its role on the Frame (streaming_hands = frame); a %s controller "
                        "turned on later won't reach the PC this session", side, side);
                stream_state_[s] = state;
            }
        }
        // No hand data (hand tracking off, the tracker stopped, the Frame asleep): our hands give both sides to the
        // controllers. Hands that hold their roles without data left games (Cyberpunk's VR mod, 2026-11-30) with
        // dead hands instead of the controllers. One role change each way, so it doesn't wear SteamVR's input down.
        bool no_data = last_fresh_ == std::chrono::steady_clock::time_point{} ||
                       now - last_fresh_ > std::chrono::milliseconds(no_data_release_ms_);
        if (no_data != no_data_) {
            no_data_ = no_data;
            log(no_data ? "no hand data for %d ms (hand tracking off or the Frame away): the controllers get both sides"
                        : "hand data again: hand tracking can take the sides back (after %d ms, unless a controller is "
                          "in that hand)",
                no_data ? no_data_release_ms_ : handover_settle_ms_);
        }
        for (int s = 0; s < 2; ++s) {
            bool raw = yield[s] || no_data;
            // A controller takes its side at once, but the hand only takes it back after the controller has been
            // out of it for handover_settle_ms: the Frame's report flickered (20 role changes in 5 s in a
            // tester's log), and every role change makes SteamVR reload every app's input bindings.
            if (raw) last_yield_[s] = now;
            yield[s] = raw || now - last_yield_[s] < std::chrono::milliseconds(handover_settle_ms_);
            if (yield[s] != yielding_[s]) {
                yielding_[s] = yield[s];
                const char* side = s ? "right" : "left";
                if (!yield[s])
                    log("%s controller put down (%s): hand tracking takes the %s side back", side,
                        no_data ? "no hand data" : *held_[s].why() ? held_[s].why() : "reported by the Frame", side);
                else if (!no_data && !kept_out[s])
                    log("%s controller in hand%s: the controller takes over the %s side", side,
                        own_held_[s] ? "" : " (reported by the Frame)", side);
            }
        }
        bfr_compat(now, fresh ? &pkt : nullptr, yield);
        for (int s = 0; s < 2; ++s)
            if (hands_[s])
                hands_[s]->update(fresh ? &pkt.hands[s] : nullptr, hmd, pkt.timestamp_ns, yield[s],
                                  have_ahead && ahead.hands[s].tracked ? &ahead.hands[s] : nullptr, ahead.timestamp_ns);
    }

    // BFR compatibility (bfr_compat = 1; the Frame only). While a PC game streams, Steam Link reads whatever holds
    // each hand role on the Frame every frame and logs "Unsupported Prop_ControllerType_String fht_hand" for ours
    // (~1150 lines a second), so vrlink.txt rolls over within minutes and Babble Frame Runtime, which finds the PC
    // from that file's UDPServerAddresses line, loses it (2026-12-02/03; showing Steam Link our hands as Frame
    // controllers through its binding didn't stop it). With this on, our hands step out of their roles while
    // streaming with the dashboard closed. The dashboard gesture brings them back first, holding its own click back,
    // and one press goes out once they hold their roles; they step out again a second after the dashboard closes.
    // Every step in or out is a role change, and SteamVR breaks input after ~185, hence off by default.
    void bfr_compat(std::chrono::steady_clock::time_point now, const wire::Packet* pkt, bool yield[2]) {
        using std::chrono::milliseconds;
        if (pkt) bfr_streaming_ = (pkt->flags & wire::kPcStreaming) != 0;
        bool dash = st_known_ ? st_dash_ : ev_dash_;
        if (dash) bfr_dash_seen_ = now, bfr_wake_until_ = {};
        if (pkt) {
            int side = -1;
            for (int s = 0; s < 2; ++s)
                if (pkt->hands[s].buttons & wire::kSystem) side = s;
            bool sys = side >= 0;
            if (sys && !bfr_sys_last_ && bfr_out_) {
                bfr_wake_until_ = now + std::chrono::seconds(5);
                bfr_press_side_ = side;
                log("BFR compatibility: dashboard gesture (%s hand), so the hands take their roles back to open it",
                    side ? "right" : "left");
            }
            bfr_sys_last_ = sys;
        }
        bool out = bfr_compat_ && on_frame_ && bfr_streaming_ && !no_data_ && now - bfr_dash_seen_ > milliseconds(1000) &&
                   now >= bfr_wake_until_;
        if (out != bfr_out_) {
            bfr_out_ = out;
            bfr_changed_ = now;
            log(out ? "BFR compatibility: streaming with the dashboard closed, so the hands step out of their roles"
                    : "BFR compatibility: the hands take their roles back (%s)",
                !bfr_compat_ ? "setting off" : !bfr_streaming_ ? "not streaming" : dash ? "dashboard open"
                                                                                       : "dashboard gesture");
        }
        // The gesture's own click is held back while the hand steps in (SteamVR hasn't given it the role yet);
        // one 150 ms press goes out once it has held the role for 300 ms.
        int force = -1;
        if (bfr_press_side_ >= 0 && !bfr_out_) {
            auto in_for = now - bfr_changed_;
            if (in_for < milliseconds(300)) force = 0;
            else if (in_for < milliseconds(450)) force = 1;
            else bfr_press_side_ = -1;
        }
        for (int s = 0; s < 2; ++s) {
            if (!hands_[s]) continue;
            hands_[s]->force_system(s == bfr_press_side_ ? force : -1);
            hands_[s]->set_bfr_out(bfr_out_ && !yield[s]);
            yield[s] = yield[s] || bfr_out_;
        }
    }

    // Controllers and hands together, per hand (rules in output/controller_handover.h): finds each side's
    // controller (rescanned every second) and asks its HeldDetector whether it's in that hand.
    void controllers_in_hands(std::chrono::steady_clock::time_point now, const wire::Packet* pkt,
                              const vr::TrackedDevicePose_t& hmd, bool yield[2]) {
        if (now - last_ctl_scan_ > std::chrono::seconds(1)) {
            last_ctl_scan_ = now;
            uint32_t found[2] = {vr::k_unTrackedDeviceIndexInvalid, vr::k_unTrackedDeviceIndexInvalid};
            auto* props = vr::VRProperties();
            std::string listing;
            for (uint32_t i = 1; i < vr::k_unMaxTrackedDeviceCount; ++i) {
                if ((hands_[0] && hands_[0]->id() == i) || (hands_[1] && hands_[1]->id() == i)) continue;
                auto c = props->TrackedDeviceToPropertyContainer(i);
                vr::ETrackedPropertyError e = vr::TrackedProp_Success;
                int32_t cls = props->GetInt32Property(c, vr::Prop_DeviceClass_Int32, &e);
                if (e != vr::TrackedProp_Success || cls == vr::TrackedDeviceClass_Invalid || cls == vr::TrackedDeviceClass_HMD) continue;
                int32_t role = props->GetInt32Property(c, vr::Prop_ControllerRoleHint_Int32, &e);
                if (e != vr::TrackedProp_Success) role = 0;
                char type[96] = "", model[96] = "", serial[96] = "";
                props->GetStringProperty(c, vr::Prop_ControllerType_String, type, sizeof(type));
                props->GetStringProperty(c, vr::Prop_ModelNumber_String, model, sizeof(model));
                props->GetStringProperty(c, vr::Prop_SerialNumber_String, serial, sizeof(serial));
                char line[400];
                std::snprintf(line, sizeof(line), "%s#%u class %d role %d type '%s' model '%s' serial '%s'", listing.empty() ? "" : "; ",
                              i, cls, role, type, model, serial);
                listing += line;
                if (cls != vr::TrackedDeviceClass_Controller) continue;
                // Steam Link forwards whatever holds each hand role on the Frame; when that's our Frame hand, the PC
                // gets a stand-in "controller" with our serial sitting exactly on the hand. Not a real controller.
                // Also skip Frametop's virtual ft_pointer controller so it never counts as a held physical controller.
                if (std::strncmp(serial, "FHT-HAND", 8) == 0 || std::strcmp(type, "ft_pointer") == 0) continue;
                int side = role == vr::TrackedControllerRole_LeftHand ? 0 : role == vr::TrackedControllerRole_RightHand ? 1 : -1;
                if (side < 0) {
                    // No role hint (some devices over Steam Link): guess the side from its names.
                    std::string n = std::string(type) + " " + model + " " + serial;
                    for (auto& ch : n) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                    if (n.find("left") != std::string::npos) side = 0;
                    else if (n.find("right") != std::string::npos) side = 1;
                }
                if (side >= 0) found[side] = i;
            }
            if (listing != ctl_listing_ || !ctl_scanned_) {
                ctl_scanned_ = true;
                ctl_listing_ = listing;
                log("other devices: %s", listing.empty() ? "none" : listing.c_str());
            }
            for (int s = 0; s < 2; ++s)
                if (found[s] != ctl_[s]) {
                    ctl_[s] = found[s];
                    if (found[s] != vr::k_unTrackedDeviceIndexInvalid) {
                        char name[128] = "";
                        vr::VRProperties()->GetStringProperty(vr::VRProperties()->TrackedDeviceToPropertyContainer(found[s]),
                                                              vr::Prop_ModelNumber_String, name, sizeof(name));
                        log("%s controller found (device %u, %s): it takes over that hand while held", s ? "right" : "left", found[s], name);
                    }
                }
        }
        vr::TrackedDevicePose_t poses[vr::k_unMaxTrackedDeviceCount]{};
        vr::VRServerDriverHost()->GetRawTrackedDevicePoses(0, poses, vr::k_unMaxTrackedDeviceCount);
        for (int s = 0; s < 2; ++s) {
            bool have = false;
            Vec3 cp{}, cv{}, cd{}, palm{};
            if (ctl_[s] != vr::k_unTrackedDeviceIndexInvalid) {
                const auto& c = poses[ctl_[s]];
                if (c.bPoseIsValid && c.bDeviceIsConnected) {
                    const auto& m = c.mDeviceToAbsoluteTracking.m;
                    have = true;
                    cp = {m[0][3], m[1][3], m[2][3]};
                    cd = {m[0][2], m[1][2], m[2][2]};
                    cv = {c.vVelocity.v[0], c.vVelocity.v[1], c.vVelocity.v[2]};
                }
            }
            ctl_have_[s] = have;
            ctl_room_[s] = cp;
            bool seen = pkt && HandDevice::palm_in_room(pkt->hands[s], hmd, palm);
            yield[s] = held_[s].update(now, have, cp, cv, seen, palm, cd);
        }
    }

private:
    void load_settings(bool first) {
        if (first) cfg_.load(settings_path());  // missing file = defaults
        if (first) {
            std::string ro = cfg_.get_string("runs_on", "auto");
            on_frame_ = ro == "frame" ? true : ro == "pc" ? false : kBuiltForFrame;
            log("running on %s%s", on_frame_ ? "the Frame" : "a PC", ro == "frame" || ro == "pc" ? " (runs_on in driver.txt)" : "");
        }
        enabled_ = cfg_.get_bool("enabled", true);
        port_ = static_cast<uint16_t>(cfg_.get_int("port", wire::kDefaultPort));
        stale_ms_ = cfg_.get_int("stale_ms", 200);
        no_data_release_ms_ = std::max(500, cfg_.get_int("no_data_release_ms", 1000));
        streaming_controllers_first_ = cfg_.get_string("streaming_hands", "frame") == "controllers";
        handover_settle_ms_ = std::max(0, cfg_.get_int("handover_settle_ms", 500));
        bfr_compat_ = cfg_.get_bool("bfr_compat", false);
        stream_start_ms_ = std::max(0, cfg_.get_int("stream_start_ms", 5000));
        head_at_capture_ = cfg_.get_bool("head_pose_at_capture", true);
        use_room_space_ = cfg_.get_bool("use_room_space_hands", true);
        pc_detect_controllers_ = cfg_.get_bool("pc_detect_controllers", false);
        head_port_ = static_cast<uint16_t>(cfg_.get_int("head_pose_port", wire::kDefaultHeadPort));
        assumed_capture_to_send_s_ = cfg_.get_int("assumed_frame_latency_ms", 40) * 1e-3;
        controllers_with_hands_ = cfg_.get_bool("controllers_with_hands", true);
        HeldSettings hs;
        hs.hold_radius_m = static_cast<float>(cfg_.get_double("controller_hold_radius_m", 0.15));
        hs.moving_mps = static_cast<float>(cfg_.get_double("controller_moving_mps", 0.10));
        hs.release_ms = cfg_.get_int("controller_release_ms", 1500);
        hs.rest_mm = static_cast<float>(cfg_.get_double("controller_rest_mm", 2.0));
        hs.rest_deg = static_cast<float>(cfg_.get_double("controller_rest_deg", 1.0));
        hs.rest_ms = cfg_.get_int("controller_rest_ms", 750);
        hs.away_ms = cfg_.get_int("controller_away_ms", 300);
        hs.rest_no_hand_ms = cfg_.get_int("controller_rest_no_hand_ms", 4000);
        for (auto& h : held_) h.set(hs);
    }

    void apply_hand_settings() {
        std::string lengths = cfg_.get_string("skeleton_lengths", "reference_scaled");
        std::string preset = cfg_.get_string("meta_filter_preset", "vr");
        MetaHandFilterPreset mp = meta_hand_filter_preset(preset);
        for (auto [key, dst] : {std::pair<const char*, PoweredParams*>{"meta_root_pos", &mp.root_pos},
                                {"meta_root_rot", &mp.root_rot}, {"meta_joint_rot", &mp.joint_rot}}) {
            std::string v = cfg_.get_string(key, "");
            if (!v.empty() && !dst->parse(v)) log("%s: expected 7 numbers, ignoring '%s'", key, v.c_str());
        }
        OneEuroParams aim_p;
        aim_p.min_cutoff_hz = static_cast<float>(cfg_.get_double("aim_min_cutoff_hz", 1.0));
        aim_p.beta = static_cast<float>(cfg_.get_double("aim_beta", 1.5));
        bool smooth = cfg_.get_bool("smooth", true);
        bool system_button = cfg_.get_bool("system_button", on_frame_);
        std::string model = cfg_.get_string("render_model", "{fht}fht_hand_invisible");
        for (int s = 0; s < 2; ++s) {
            if (!hands_[s]) continue;
            SkeletonFix f = default_skeleton_fix(s ? Side::Right : Side::Left);
            f.reference_lengths = lengths != "tracked";
            f.palm_roll = static_cast<float>(cfg_.get_double("palm_roll", 0.0));
            f.finger_twist_fit = static_cast<float>(cfg_.get_double("finger_twist_fit", 0.0));
            f.palm_shape = static_cast<float>(cfg_.get_double("palm_shape", 0.0));
            f.palm_shape_outer = static_cast<float>(cfg_.get_double("palm_shape_outer", 0.0));
            f.palm_keep_knuckles = static_cast<float>(cfg_.get_double("palm_keep_knuckles", 1.0));
            std::string anchor = cfg_.get_string("skeleton_anchor", "none");
            f.anchor = anchor == "index_tip" ? SkeletonFix::Anchor::IndexTip
                     : anchor == "pinch"     ? SkeletonFix::Anchor::Pinch
                     : anchor == "fingertips" ? SkeletonFix::Anchor::Fingertips
                                             : SkeletonFix::Anchor::None;
            f.wrist_fit = static_cast<float>(cfg_.get_double("wrist_fit", 0.0));
            f.wrist_fit_position = static_cast<float>(cfg_.get_double("wrist_fit_position", 0.5));
            auto mm3 = [&](const char* key, const char* def = "0 0 0") {
                Vec3 v{0, 0, 0};
                std::sscanf(cfg_.get_string(key, def).c_str(), "%f %f %f", &v.x, &v.y, &v.z);
                return v;
            };
            f.wrist_turn_deg = mm3("wrist_turn", "-5 -5 20");
            f.palm_thumb_offset_mm = mm3("palm_thumb_offset");
            f.palm_index_offset_mm = mm3("palm_index_offset");
            f.palm_middle_offset_mm = mm3("palm_middle_offset");
            f.palm_ring_offset_mm = mm3("palm_ring_offset");
            f.palm_little_offset_mm = mm3("palm_little_offset");
            f.finger_length = static_cast<float>(cfg_.get_double("finger_length", 1.0));
            f.tracked_blend = static_cast<float>(cfg_.get_double("skeleton_blend", 0.0));
            hands_[s]->set_fix(f);
            hands_[s]->set_lengths(lengths == "reference_scaled");
            hands_[s]->set_system_button(system_button);
            hands_[s]->set_priorities(cfg_.get_int("hand_priority_tracked", 1000), cfg_.get_int("hand_priority_lost", -1000));
            hands_[s]->set_smoothing(smooth, mp, aim_p);
            // The laser uses Meta's system-pointer filter by default (aim_filter = meta_pointer); classic = one-euro.
            // Anything but "classic" means Meta's filter: "meta" used to fall through to classic (a jittery laser).
            hands_[s]->set_pointer_filter(cfg_.get_string("aim_filter", "meta_pointer") != "classic",
                                          meta_hand_filter_preset("pointer"));
            hands_[s]->set_interpolation(static_cast<float>(cfg_.get_double("interp_delay_ms", 0)),
                                         static_cast<float>(cfg_.get_double("interp_extrapolate_ms", 20)),
                                         static_cast<float>(cfg_.get_double("interp_velocity", 1)),
                                         static_cast<float>(cfg_.get_double("interp_predict_ms", 0)),
                                         cfg_.get_bool("interp_lookahead", true));
            hands_[s]->set_max_speed(static_cast<float>(cfg_.get_double("max_hand_speed_mps", mp.max_speed[0])));
            // The hand model (fht_handview, on the Frame) is fed the same way as the debug skeleton view.
            hands_[s]->set_debug_view(cfg_.get_bool("debug_skeleton", false) || hand_model_wanted());
            hands_[s]->set_lookahead_blend(static_cast<float>(cfg_.get_double("interp_lookahead_ease_ms", 30)),
                                           static_cast<float>(cfg_.get_double("interp_lookahead_still_mps", 0.05)),
                                           static_cast<float>(cfg_.get_double("interp_lookahead_full_mps", 0.20)));
            hands_[s]->set_swipe_accel(static_cast<float>(cfg_.get_double("swipe_accel_s", 0)),
                                       static_cast<float>(cfg_.get_double("swipe_accel_start", 0.4)));
            hands_[s]->set_render_model(cfg_.get_string(std::string("render_model_") + (s ? "right" : "left"), model));
            std::string dp = cfg_.get_string("device_pose", "auto");
            auto v3 = [&](const char* key) {
                Vec3 v{0, 0, 0};
                std::sscanf(cfg_.get_string(key, "0 0 0").c_str(), "%f %f %f", &v.x, &v.y, &v.z);
                return v;
            };
            hands_[s]->set_device_pose(dp == "aim" ? HandDevice::DeviceMode::Aim : dp == "index" ? HandDevice::DeviceMode::Index
                                                                                                : HandDevice::DeviceMode::Auto,
                                       v3("index_pose_offset"), v3("index_pose_turn"));
        }
        log("hand settings: smoothing %s (Meta's %s preset), skeleton lengths %s", smooth ? "on" : "off", preset.c_str(),
            lengths.c_str());
        if (cfg_.get_string("motion", "interpolate") != "interpolate")
            log("motion = %s: removed (2026-11-23); hands are always interpolated", cfg_.get_string("motion", "").c_str());
    }

    void receive_loop() {
        char buf[4096];
        uint32_t bad = 0;
        while (running_) {
            uint32_t from = 0;
            int n = sock_.recv(buf, sizeof(buf), 100, &from);
            if (n <= 0) continue;
            wire::Packet p;
            if (!read_packet(buf, n, p)) {
                if (bad++ % 500 == 0) log("ignored %d-byte packet (wrong program or version?)", n);
                continue;
            }
            // Stay with the Frame we're getting hands from; another one (a second setup on the network) is taken only
            // once ours has been quiet for 3 s (it restarted on another address, or it's gone). No settings needed.
            auto t = std::chrono::steady_clock::now();
            uint32_t cur = hand_sender_.load();
            if (from && cur && from != cur && t - sender_at_ < std::chrono::seconds(3)) {
                if (t - other_logged_ > std::chrono::seconds(30)) {
                    other_logged_ = t;
                    log("ignoring hands from %u.%u.%u.%u: already getting them from %u.%u.%u.%u", from >> 24,
                        (from >> 16) & 255, (from >> 8) & 255, from & 255, cur >> 24, (cur >> 16) & 255,
                        (cur >> 8) & 255, cur & 255);
                }
                continue;
            }
            if (!got_first_) {
                got_first_ = true;
                log("first hand packet received (%d bytes)", n);
            }
            if (from) {
                if (cur && from != cur)
                    log("now getting hands from %u.%u.%u.%u", from >> 24, (from >> 16) & 255, (from >> 8) & 255,
                        from & 255);
                hand_sender_ = from;
                sender_at_ = t;
            }
            std::lock_guard<std::mutex> l(inbox_.m);
            if (p.flags & wire::kAhead) {
                inbox_.ahead = p;
                inbox_.have_ahead = true;
                continue;
            }
            inbox_.packet = p;
            inbox_.have = true;
            inbox_.received = std::chrono::steady_clock::now();
        }
    }

    // The hand model on the Frame (hand_model in driver.txt): drawn by fht_handview, which the Frame's driver starts
    // with SteamVR and which reads its look from driver.txt too. The PC has no fht_handview.
    bool hand_model_wanted() {
        // Default off in Frametop (Frametop renders hands with its own ft-handview; games render their own).
        std::string m = cfg_.get_string("hand_model", "off");
        // Read by fht_handview; asked here too so they aren't reported as unknown settings.
        cfg_.get_string("hand_color", "auto");
        cfg_.get_string("hand_edge_color", "auto");
        cfg_.get_string("hand_model_when", "auto");
        cfg_.get_string("hand_model_fit", "auto");
        cfg_.get_double("hand_model_palm_mm", 8);
        cfg_.get_double("hand_model_finger_width", 100);
        cfg_.get_double("hand_ghost_body", 0.10);
        cfg_.get_double("hand_ghost_edge", 0.85);
        return on_frame_ && m != "off";
    }

    // Start fht_handview (Frame only) while the hand model or the debug skeleton is on, and again if it stops; it
    // quits when SteamVR does, or by itself when both are turned off. Its output goes to fht_handview.log next to it.
    void manage_handview(std::chrono::steady_clock::time_point now) {
#ifdef _WIN32
        (void)now;
#else
        if (!on_frame_) return;
        if (handview_pid_ > 0) {
            int st = 0;
            if (waitpid(handview_pid_, &st, WNOHANG) == handview_pid_) {
                bool quick = now - handview_started_ < std::chrono::seconds(20);
                log("fht_handview stopped (%s %d)%s", WIFEXITED(st) ? "exit" : "signal",
                    WIFEXITED(st) ? WEXITSTATUS(st) : WTERMSIG(st),
                    quick ? "; see fht_handview.log" : "");
                handview_fails_ = quick ? handview_fails_ + 1 : 0;
                handview_pid_ = 0;
            }
        }
        bool want = cfg_.get_bool("debug_skeleton", false) || hand_model_wanted();
        if (!want || handview_pid_ > 0 || now - started_ < std::chrono::seconds(3)) return;
        if (handview_fails_ >= 5) return;  // logged as it happened; a driver.txt change tries again
        if (handview_fails_ > 0 && now - handview_started_ < std::chrono::seconds(30)) return;
        const char* home = std::getenv("HOME");
        std::string dir = std::string(home ? home : ".") + "/.local/share/frame-hand-tracking/bin/";
        std::string exe = dir + "fht_handview", logf = dir + "fht_handview.log";
        if (access(exe.c_str(), X_OK) != 0) {
            if (!handview_missing_logged_) log("hand model: %s isn't installed (run the installer)", exe.c_str());
            handview_missing_logged_ = true;
            return;
        }
        // Its environment without SteamVR's library and preload paths, as if started from a shell.
        std::vector<std::string> env_s;
        for (char** e = environ; *e; ++e)
            if (std::strncmp(*e, "LD_PRELOAD=", 11) != 0 && std::strncmp(*e, "LD_LIBRARY_PATH=", 16) != 0)
                env_s.push_back(*e);
        std::vector<char*> env;
        for (auto& e : env_s) env.push_back(e.data());
        env.push_back(nullptr);
        const char* argv[] = {exe.c_str(), "--from-driver", nullptr};
        handview_started_ = now;
        pid_t pid = fork();
        if (pid == 0) {  // child: only calls that are safe between fork and exec
            setsid();
            sigset_t all;
            sigemptyset(&all);
            sigprocmask(SIG_SETMASK, &all, nullptr);
            int fd = open(logf.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
            if (fd >= 0) {
                dup2(fd, 1);
                dup2(fd, 2);
            }
            for (int i = 3; i < 4096; ++i) close(i);
            execve(exe.c_str(), const_cast<char* const*>(argv), env.data());
            _exit(127);
        }
        if (pid < 0) {
            log("hand model: couldn't start fht_handview");
            ++handview_fails_;
            return;
        }
        handview_pid_ = pid;
        log("hand model: started fht_handview (pid %d)", static_cast<int>(pid));
#endif
    }

#ifndef _WIN32
    pid_t handview_pid_ = 0;
#endif
    std::chrono::steady_clock::time_point handview_started_{};
    int handview_fails_ = 0;
    bool handview_missing_logged_ = false;

    Config cfg_;
    bool on_frame_ = kBuiltForFrame;  // see kBuiltForFrame (runs_on in driver.txt)
    bool enabled_ = true;
    uint16_t port_ = wire::kDefaultPort;
    int stale_ms_ = 200;
    bool head_at_capture_ = true, use_room_space_ = true, room_space_logged_ = false;
    bool pc_detect_controllers_ = false;
    double assumed_capture_to_send_s_ = 0.04;  // PC: the Frame's camera-to-packet time, which the PC can't see
    double age_sum_ = 0, age_max_ = 0, turn_sum_ = 0, turn_max_ = 0;
    HeadHistory head_history_;
    int age_n_ = 0;
    std::chrono::steady_clock::time_point last_age_log_{};
    // Network delay tracking (PC over Steam Link): see RunFrame.
    uint32_t last_seq_ = 0;
    // Choppiness check (logged with the age every 10 s): packet arrivals, their capture times, SteamVR frames.
    Pacing pace_arrive_, pace_capture_, pace_run_;
    uint32_t pace_seq_ = 0;
    std::chrono::steady_clock::time_point pace_rx_{}, last_run_{};
    int64_t pace_ts_ = 0;
    bool net_have_ = false;
    int64_t net_cur_ = 0, net_prev_ = 0, net_min_ = 0, net_block_start_ = 0;
    double late_sum_ = 0, late_max_ = 0;
    int late_n_ = 0;
    UdpSocket sock_, head_tx_;
    std::atomic<uint32_t> hand_sender_{0};  // IPv4 of the Frame sending hands (head poses go back there)
    std::chrono::steady_clock::time_point sender_at_{}, other_logged_{};  // receive thread only
    uint32_t head_dest_logged_ = 0;
    std::chrono::steady_clock::time_point last_hello_{}, hello_ips_at_{};
    std::vector<uint32_t> hello_ips_;
    bool hello_logged_ = false;
    bool head_err_logged_ = false;
    unsigned head_sent_ = 0, head_invalid_ = 0;
    std::chrono::steady_clock::time_point last_head_log_{};
    uint16_t head_port_ = wire::kDefaultHeadPort;
    std::thread rx_;
    std::atomic<bool> running_{false};
    Inbox inbox_;
    bool got_first_ = false;
    std::unique_ptr<HandDevice> hands_[2];
    // fht_handview's word on what SteamVR shows (see debugview::StatePacket). Not on Windows: no fht_handview there,
    // and a listening socket would bring up the firewall prompt.
    UdpSocket state_rx_;
    bool state_rx_ok_ = false, state_rx_tried_ = false;
    std::chrono::steady_clock::time_point state_heard_{};
    void poll_shown(std::chrono::steady_clock::time_point now) {
#ifndef _WIN32
        if (!on_frame_) return;  // fht_handview runs only on the Frame
        if (!state_rx_tried_) {
            state_rx_tried_ = true;
            std::string err;
            state_rx_ok_ = state_rx_.bind(debugview::kStatePort, err);
            if (!state_rx_ok_) log("fht_handview's dashboard state: %s (falls back to dashboard events)", err.c_str());
        }
        if (!state_rx_ok_) return;
        debugview::StatePacket sp;
        uint32_t from = 0;
        bool got = false;
        for (int n; (n = state_rx_.recv(&sp, sizeof(sp), 0, &from)) > 0;) {
            if (n != sizeof(sp) || sp.magic != debugview::kStateMagic || sp.version != 1 || from != 0x7F000001) continue;
            got = true;
            state_heard_ = now;
            st_known_ = true, st_dash_ = sp.dashboard != 0;
            for (auto& h : hands_)
                if (h) h->set_shown(true, sp.dashboard != 0, sp.game != 0);
        }
        // Quiet for a second (fht_handview quit, or isn't running): back to the events.
        if (!got && state_heard_ != std::chrono::steady_clock::time_point{} && now - state_heard_ > std::chrono::seconds(1)) {
            state_heard_ = {};
            st_known_ = false;
            for (auto& h : hands_)
                if (h) h->set_shown(false, false, false);
        }
#else
        (void)now;
#endif
    }
    bool controllers_with_hands_ = true, yielding_[2] = {false, false}, own_held_[2] = {false, false};
    bool no_data_ = false, streaming_controllers_first_ = true;
    // BFR compatibility (bfr_compat): see bfr_compat().
    bool bfr_compat_ = false, bfr_streaming_ = false, bfr_out_ = false, bfr_sys_last_ = false;
    int bfr_press_side_ = -1;
    std::chrono::steady_clock::time_point bfr_dash_seen_{}, bfr_wake_until_{}, bfr_changed_{};
    bool ev_dash_ = true, st_known_ = false, st_dash_ = false;
    int stream_state_[2] = {0, 0};
    int no_data_release_ms_ = 3000, handover_settle_ms_ = 500, stream_start_ms_ = 5000;
    bool stream_on_ = false;
    std::chrono::steady_clock::time_point stream_since_{};
    std::chrono::steady_clock::time_point last_fresh_{}, last_yield_[2]{};
    bool ctl_have_[2] = {false, false};
    Vec3 ctl_room_[2]{};
    bool ctl_scanned_ = false;
    HeldDetector held_[2];
    uint32_t ctl_[2] = {vr::k_unTrackedDeviceIndexInvalid, vr::k_unTrackedDeviceIndexInvalid};
    std::string ctl_listing_;
    std::chrono::steady_clock::time_point last_ctl_scan_{};
#ifdef FHT_ABI_SHIM
    DeviceShim shims_[2]{};
#endif
    std::chrono::steady_clock::time_point last_settings_check_{};
    std::chrono::steady_clock::time_point started_ = std::chrono::steady_clock::now();
};

Provider g_provider;

}  // namespace

FHT_EXPORT void* HmdDriverFactory(const char* interface_name, int* return_code) {
    if (std::strcmp(interface_name, vr::IServerTrackedDeviceProvider_Version) == 0) return &g_provider;
    if (return_code) *return_code = vr::VRInitError_Init_InterfaceNotFound;
    return nullptr;
}
