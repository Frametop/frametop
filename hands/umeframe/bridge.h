// Pure-math Frametop bridge for ft-hands-ume (no ONNX Runtime or OpenVR dependency):
//   - UmeHeadHistory:       1 s HMD pose ring buffer with slerp/lerp lookup at capture_ns
//   - RoomHandSmoother:     Meta PoweredOneEuroFilterV3 + chain rebuild in room space
//   - UmeHandPublisher:     publishes fh_hands_v4_t (v1 landmarks+capsules, v2 fit, v3 head, v4 motion)
//   - UmeGestureTracker:    MetaPinch (+ optional MGV32 hybrid) + Frametop curl-based Grip
//   - UmeGesturePublisher:  publishes fh_gestures_t preserving monotonic begins/ends counters
//   - UmeProfile:           atomic load/save of learned hand scale and 5-digit ratios
//   - resolve_ume_models(): selects Meta DPE drop-in vs split UmeTrack vs monolithic UmeTrack
#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

#include "fht/hand.h"
#include "fht/math.h"
#include "gestures/gestures.h"
#include "gestures/powered_one_euro.h"

extern "C" {
#include "../include/fh_gestures.h"
#include "../include/fh_hands.h"
}

namespace fht::bridge {

// ---------------------------------------------------------------- Head pose history

class UmeHeadHistory {
public:
    void add(int64_t t_ns, const Pose& world_from_head);
    // Interpolated HMD pose at t_ns; if t_ns is slightly newer than latest (within 50 ms)
    // clamps to latest; returns false if empty or t_ns is older than the oldest sample by > 50 ms.
    bool at(int64_t t_ns, Pose& out) const;
    size_t size() const { return entries_.size(); }

private:
    struct Entry {
        int64_t t_ns = 0;
        Pose pose{};
    };
    std::deque<Entry> entries_;
};

// ---------------------------------------------------------------- Room-space smoother

class RoomHandSmoother {
public:
    explicit RoomHandSmoother(const std::string& preset = "vr");
    void set_preset(const std::string& preset);
    void set_enabled(bool on) { enabled_ = on; }
    void reset(int side);
    void reset_all() { reset(0), reset(1); }

    // Smooths `hand` (in capture-time head frame) inside room space defined by `world_from_head`,
    // then converts back to capture-time head frame. Returns smoothed HandState.
    HandState filter(int side, const HandState& hand, const Pose& world_from_head, bool head_valid);

    // Exposed for tests: rebuilds OpenXR finger chains from wrist-relative joint orientations.
    static void rebuild_chains(std::array<Vec3, kJointCount>& lp, const std::array<Quat, kJointCount>& lq);

private:
    struct SideFilter {
        bool ready = false;
        PoweredOneEuroVec3 root_pos;
        PoweredOneEuroQuat root_rot;
        std::array<PoweredOneEuroQuat, kJointCount> joint_rot;
    };
    bool enabled_ = true;
    MetaHandFilterPreset preset_{};
    SideFilter side_[2];
};

// ---------------------------------------------------------------- Hands v4 publisher

struct HandSnapshot {
    HandState hand;   // capture-time head frame (OpenXR 26 joints)
    uint32_t id = 0;  // stable while continuously tracked
    bool settled = false;
};

class UmeHandPublisher {
public:
    bool open(const std::string& run_dir, std::string& err);
    void use(fh_hands_v4_t* mem);   // tests / offline replay
    // Writes up to 2 hands in capture-time head frame; `head_valid` stamps FH_HEAD_VALID
    // and FH_SPACE_STANDING in src.
    void write(const std::vector<HandSnapshot>& hands, uint64_t capture_ns, uint64_t publish_ns,
               const Pose& world_from_head, bool head_valid);

    // Pure helpers (unit tested)
    static Vec3 arm_elbow(Vec3 wrist, Vec3 mid_knuckle, int side_sign, float forearm_m, Vec3 up);
    static void fill_hand_records(const HandSnapshot& snap, uint64_t capture_ns, Vec3 vel_fast, Vec3 angvel_fast,
                                  Vec3 vel_slow, Vec3 angvel_slow, fh_hand_t& out_v1, fh_hand_fit_t& out_fit,
                                  fh_hand_motion_t& out_motion, fh_capsule_t* capsules, uint32_t& ncaps);

private:
    struct MotionState {
        uint32_t id = 0;
        int64_t prev_ns = 0;
        Vec3 prev_palm{};
        Quat prev_wrist{};
        Vec3 vel_fast{}, angvel_fast{};
        Vec3 vel_slow{}, angvel_slow{};
    };
    void stamp();
    fh_hands_v4_t* file_ = nullptr;
    fh_hands_t* out_ = nullptr;
    uint64_t seq_ = 0;
    MotionState motion_[2];
};

// ---------------------------------------------------------------- Gestures (MetaPinch + Grip)

struct GestureConfig {
    MetaPinchSettings meta_pinch{};
    bool hybrid_pinch = true;
    int hybrid_window_ms = 200;
    float fist_curl = 1.2f;
    float middle_other_margin_m = 0.01f;
    float middle_index_extended_min = 1.5f;
    double grace_s = 0.25;
    double grip_takeover_s = 0.10;
    double grip_begin = 1.2;
    double grip_end = 1.45;
    int grip_end_frames = 2;
    double grip_armed_s = 1.0;
    double grip_max_down_deg = 35.0;
    double grip_min_ahead_m = 0.15;
    double grip_thumb_off_m = 0.03;
};

class UmeGestureTracker {
public:
    explicit UmeGestureTracker(const GestureConfig& cfg = {});
    void update(const HandSnapshot* left, const HandSnapshot* right, int64_t capture_ns);
    void release(int64_t t_ns);

    const fh_pinch_t& pinch(int side) const { return pinch_[side ? 1 : 0]; }
    const fh_pinch_t& pinch2(int side) const { return pinch2_[side ? 1 : 0]; }
    const fh_pinch_t& grip(int side) const { return grip_[side ? 1 : 0]; }
    bool engaged() const;
    const GestureConfig& config() const { return cfg_; }

    struct Event {
        int side = 0;
        const char* kind = "";   // "pinch" | "pinch2" | "grip"
        const char* what = "";   // "begin" | "end" | "lost"
        float value = 0;
    };
    std::vector<Event> events;

private:
    struct PinchState {
        MetaPinch detector;
        bool hybrid_on = false;
        int64_t ml_start_until = 0;
        bool held_back = false;
        uint32_t follow_id = 0;
        int64_t seen_ns = 0;
        int frames_tracked = 0;
    };
    struct GripState {
        uint32_t follow_id = 0;
        int open_frames = 0;
        int64_t seen_ns = 0;
        int64_t open_ns = 0;
    };
    void end_slot(fh_pinch_t& slot, int side, const char* kind, int64_t t_ns, bool lost);

    GestureConfig cfg_;
    fh_pinch_t pinch_[2]{}, pinch2_[2]{}, grip_[2]{};
    PinchState ps_[2], ps2_[2];
    GripState gs_[2];
};

class UmeGesturePublisher {
public:
    bool open(const std::string& run_dir, const UmeGestureTracker& g, std::string& err);
    void use(fh_gestures_t* mem, const UmeGestureTracker& g);
    void write(const UmeGestureTracker& g, uint64_t capture_ns, uint64_t publish_ns);
    void end_left_down(uint64_t now_ns);

private:
    void stamp();
    void end_down(uint64_t now_ns);
    fh_gestures_t* out_ = nullptr;
    uint64_t seq_ = 0;
    uint32_t last_begins_[3][2]{}, last_ends_[3][2]{};
};

// ---------------------------------------------------------------- Profile persistence

struct UmeHandProfile {
    float scale = 1.0f;
    std::array<float, 5> digits{1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
    bool shape_applied = false;
    bool valid = false;
};

std::string default_profile_path();
bool load_profile(const std::string& path, UmeHandProfile& out);
bool save_profile(const std::string& path, const UmeHandProfile& p);

// ---------------------------------------------------------------- Model directory discovery

struct UmeModelLayout {
    std::string umetrack_dir;
    std::string mediapipe_dir;
    std::string model_mode;   // "meta_int8" | "meta" | "int8" | "float"
    bool split = false;
    bool ok = false;
    std::string summary;
    std::string error;
};

std::string default_models_dir();
UmeModelLayout resolve_ume_models(const std::string& root_dir, const std::string& pref = "auto");

}  // namespace fht::bridge
