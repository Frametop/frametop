// Turns per-camera 21-landmark hands into 3D hands in the head frame, and those into OpenXR's 26 joints.
// Pure maths (no models), unit tested.
//
// One camera: the landmark model's metric hand shape is placed along the landmark rays (least squares on the
// distance of each joint from its ray). Two or more cameras: each joint is triangulated from its rays.
#pragma once
#include <array>
#include <vector>

#include "fht/hand.h"
#include "fht/math.h"

namespace fht::mediapipe {

constexpr int kMpJoints = 21;

struct CameraHand {
    int camera = 0;
    bool right = false;
    float right_score = -1;                   // model's handedness (0 left .. 1 right); <0 = use `right` as given
    float presence = 0;
    Vec3 origin;                              // camera center, head frame
    std::array<Vec3, kMpJoints> rays{};       // unit rays from origin, head frame
    std::array<Vec3, kMpJoints> shape{};      // metric hand shape (any origin), head-frame axes
};

struct Hand3D {
    bool right = false;
    float presence = 0;
    int cameras = 0;                          // how many views went in
    std::array<Vec3, kMpJoints> joints{};     // head frame, meters
};

// Places one camera's hand in 3D (shape along the rays).
std::array<Vec3, kMpJoints> place_mono(const CameraHand& h);

// Point closest to a set of rays (least squares). False if the rays are too close to parallel.
bool triangulate(const std::vector<Vec3>& origins, const std::vector<Vec3>& dirs, Vec3& out);

// Last frame's hands, so a hand keeps its side while it is followed.
struct FusePrevious {
    bool valid[2] = {false, false};  // [0] left, [1] right
    Vec3 wrist[2] = {};
};

// Groups the views by hand (wrists within `max_gap` m, one view per camera), picks left/right (last frame's side
// first, then the cameras' vote, then which side of the head it is on), and places each hand: MediaPipe's own metric hand shape, moved and
// turned to best match the joints triangulated from all views (fingers keep their real lengths, so a noisy
// fingertip can't fake a pinch).
std::vector<Hand3D> fuse(const std::vector<CameraHand>& views, float max_gap = 0.12f, const FusePrevious* prev = nullptr);

// Best rotation + translation taking `from` onto `to` (Horn's method), weighted.
Pose fit_rigid(const std::array<Vec3, kMpJoints>& from, const std::array<Vec3, kMpJoints>& to,
               const std::array<float, kMpJoints>& weight);

// MediaPipe's 21 points -> OpenXR's 26 joints with orientations (-Z along the bone, +Y out of the back of the hand).
// Metacarpal joints and the palm are interpolated (MediaPipe has no metacarpal bases except the thumb's).
HandState to_openxr(const Hand3D& h, int64_t timestamp_ns);

// The other way, for tests and for feeding a known hand back in: 26 OpenXR joints -> MediaPipe's 21.
std::array<Vec3, kMpJoints> from_openxr(const HandState& h);

}  // namespace fht::mediapipe
