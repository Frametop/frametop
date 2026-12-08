// Tracking backend interface. Every model (MediaPipe, UmeTrack, Meta firmware) sits behind this.
#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "common/camera_model.h"
#include "common/config.h"
#include "fht/hand.h"

namespace fht {

// One tracking camera. Intrinsics and placement come from the Frame's factory calibration
// (common/frame_calibration.h); `calibrated` is false if it couldn't be loaded.
struct CameraCalibration {
    std::string name;            // slam_left | slam_right | upper_left | upper_right
    int width = 0, height = 0;
    bool calibrated = false;
    KB4 kb4;                     // Kannala-Brandt, camera frame x right / y down / z forward
    Pose head_from_camera;       // camera frame -> HMD (head) frame
};

// One mono image. Color sources are converted to luma before this point.
struct CameraFrame {
    int camera_index = 0;        // into CameraRig::cameras
    int64_t timestamp_ns = 0;    // middle of exposure, CLOCK_MONOTONIC
    int width = 0, height = 0, stride = 0;
    const uint8_t* data = nullptr;  // 8-bit gray; valid only during Backend::process()
};

struct CameraRig {
    std::vector<CameraCalibration> cameras;
};

struct BackendInput {
    std::vector<CameraFrame> frames;  // frames captured together (one per camera, may be a subset)
    Pose head;                        // HMD pose at the frames' timestamp, tracking space (world from head)
    bool head_valid = false;          // false: no head poses (head is identity; work head-relative)
    uint8_t paused = 0;               // bit 0 left, bit 1 right: holding a controller, so don't track or look for it
    // Positions (tracking space, like head) of the controllers in paused hands, when known: finds there are the
    // hand holding it, often labeled as the other side.
    uint8_t controller_valid = 0;
    Vec3 controller[2]{};
    // Optional head-frame palm centers of hands already confidently tracked by an outer tracker
    // (e.g. UmeTrack), so a finder backend can skip palm candidates overlapping them.
    std::vector<Vec3> ignore_hands;
};

struct BackendOutput {
    std::array<HandState, 2> hands;   // [0] left, [1] right, joints in the HMD frame
    // Optional look-ahead (Meta's motion model): each hand one camera frame later, same frame as `hands`.
    std::array<HandState, 2> ahead;
    std::array<bool, 2> has_ahead{false, false};
};

class Backend {
public:
    virtual ~Backend() = default;
    virtual std::string name() const = 0;
    // Load models; false + message on failure (e.g. model files missing).
    virtual bool init(const CameraRig& rig, const Config& config, std::string& error) = 0;
    virtual BackendOutput process(const BackendInput& in) = 0;
    // Hint for the power plan: true when no hand is being tracked (daemon lowers the frame rate).
    virtual bool idle() const = 0;
};

// Factory: "null", "synthetic", "mediapipe", "umetrack". Returns nullptr for unknown or not-built backends.
std::unique_ptr<Backend> make_backend(const std::string& name);

// The user's choice (`backend` in handtracking.conf): auto | meta | umetrack | synthetic, plus mediapipe and null for
// testing. Returns the backend to build and writes the model settings the choice implies into `cfg` (the backend's
// copy; settings the user wrote themselves win). `note` says what was picked, for the log.
//   meta     = Meta's tracking model (fwdpe_*), Meta's hand detector, Meta's microgestures if mg_v32 is there
//   umetrack = UmeTrack's public model, MediaPipe's palm detector finding the hands
//   auto     = meta if its files are installed, else umetrack, else MediaPipe alone (no private files needed)
// Older configs still work: backend = umetrack with umetrack_model = meta / meta_int8 is meta.
std::string resolve_backend(const std::string& choice, Config& cfg, std::string& note);

// What to try when `backend` (with the settings resolve_backend gave it) fails to start: Meta's models -> UmeTrack
// (the installer always puts UmeTrack next to them) -> MediaPipe alone -> "" (nothing left).
std::string fallback_backend(const std::string& backend, const Config& cfg);

}  // namespace fht
