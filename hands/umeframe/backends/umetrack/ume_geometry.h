// UmeTrack's hand skeleton and crop geometry, ported from facebookresearch/UmeTrack (lib/common/hand_skinning.py,
// lib/common/crop.py, lib/tracker/perspective_crop.py). Portable: no ONNX Runtime here.
//
// Conventions (theirs): the skeleton is a LEFT hand, x along the fingers, wrist at the origin, meters. A right hand
// is the left skeleton under a transform that includes a mirror (det -1). Crop cameras are pinhole, OpenCV axes
// (x right, y down, z forward); a right hand's crop is mirrored so the network only ever sees left hands.
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "common/camera_model.h"
#include "fht/math.h"

namespace fht::umetrack {

constexpr int kJoints = 22;     // 20 finger joints (4 per digit, thumb first) + 2 wrist (unused, always 0)
constexpr int kLandmarks = 21;  // UmeTrack order: 5 tips, wrist, thumb 2, index 3, middle 3, ring 3, pinky 3, palm
constexpr int kCropSize = 96;

// 4x4 transform, row-major, may include a mirror.
struct Mat4 {
    double m[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
    static Mat4 from_pose(const Pose& p);
    static Mat4 scale(double sx, double sy, double sz);
    Vec3 apply(Vec3 p) const;      // point
    Vec3 rotate(Vec3 v) const;     // direction (upper 3x3)
    Vec3 translation() const { return {float(m[0][3]), float(m[1][3]), float(m[2][3])}; }
    double det3() const;
    Mat4 inverse() const;          // general (affine) inverse
    void to_floats(float* out) const;
};
Mat4 operator*(const Mat4& a, const Mat4& b);

// Best rotation + translation taking from[i] onto to[i] (no mirror, unweighted), as a Mat4.
Mat4 procrustes(const Vec3* from, const Vec3* to, int n);

struct HandSkeleton {
    std::array<Vec3, kJoints> axes{}, rest{};     // joint rotation axes, joint rest positions (meters)
    std::array<Vec3, kLandmarks> landmark_rest{};
    std::array<std::array<int, 3>, kLandmarks> bone_index{};
    std::array<std::array<float, 3>, kLandmarks> bone_weight{};
    std::array<std::array<float, 2>, kJoints> limits{};
    std::array<Vec3, 7> wrist_rigid_points{};      // what the network's wrist output is fitted to
    float scale = 1.0f;

    bool load(const std::string& path, std::string& error);
    // Same skeleton scaled (hand size).
    HandSkeleton scaled(float s) const;
    // Same skeleton with the thumb (past its base, the CMC pivot) k times as long: hands differ from the generic one's
    // proportions, and a uniform size leaves some thumbs 1-2 cm long (Minty, 2026-11-25).
    HandSkeleton with_thumb(float k) const { return with_digits({k, 1, 1, 1, 1}); }
    // Each digit (thumb, index, middle, ring, little) k[d] times as long past its base (thumb: CMC; fingers: knuckle),
    // for hands whose fingers relate to each other differently from the generic hand's.
    HandSkeleton with_digits(const std::array<float, 5>& k) const;
    // Landmarks (UmeTrack order) for joint angles (radians) and a wrist transform.
    std::array<Vec3, kLandmarks> skin(const std::array<float, kJoints>& angles, const Mat4& wrist) const;
    std::array<float, kJoints> neutral_angles() const;  // halfway between the joint limits
    // Thumb base (CMC): the first thumb joint's pivot, which only depends on the wrist.
    Vec3 thumb_base(const Mat4& wrist) const { return wrist.apply(rest[0]); }
};

// UmeTrack landmarks -> MediaPipe's 21 (wrist, thumb CMC/MCP/IP/tip, then 4 per finger MCP/PIP/DIP/tip).
std::array<Vec3, kLandmarks> to_mediapipe_order(const std::array<Vec3, kLandmarks>& ume, Vec3 thumb_base);

// Wrist transform placing the skeleton's open (zero-angle) palm onto MediaPipe-order 3D landmarks. For a right hand
// the result includes the mirror.
Mat4 wrist_from_mediapipe(const HandSkeleton& skel, const std::array<Vec3, kLandmarks>& mp, bool right);

// A Frame camera as the crops see it.
struct SourceCamera {
    int index = -1;
    KB4 kb4;
    int width = 0, height = 0;
    Mat4 head_from_camera;
};

struct CropCamera {
    int source = -1;          // SourceCamera::index
    Mat4 world_to_eye;        // head frame (meters) -> crop eye, includes the mirror for right hands
    double f = 0, c = 47.5;   // pinhole focal / center (square, kCropSize)
};

// How many of `points` (head frame) land inside the camera's image.
int visible_points(const SourceCamera& cam, const Vec3* points, int n);

// Crop camera at the source camera's position looking at the points' bounding-box center, rolled so that `up`
// (head frame) points up in the crop, zoomed so all points fit (x focal_multiplier). False if impossible.
bool make_crop(const SourceCamera& cam, const Vec3* points, int n, bool mirror, Vec3 up, float focal_multiplier,
               CropCamera& out);

// Resamples the source image into the crop (bilinear, 0-1 floats, 0 outside).
void warp_crop(const SourceCamera& cam, const CropCamera& crop, const uint8_t* image, int stride, float* out);

}  // namespace fht::umetrack
