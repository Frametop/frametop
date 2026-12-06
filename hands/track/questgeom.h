// The hand skeleton and crop geometry Meta's Quest hand model (and UmeTrack, the same contract) works in, ported
// from UmeFrame (MIT, github.com/Minty245/UmeFrame, its UmeTrack geometry), itself a port of UmeTrack's
// hand_skinning.py and perspective_crop.py.
//
// Their conventions: the skeleton is a LEFT hand, x along the fingers, wrist at the origin, metres. A right hand is
// the left skeleton under a transform that includes a mirror (det -1). Crop cameras are pinhole with OpenCV axes
// (x right, y down, z forward), and a right hand's crop is mirrored, so the network only ever sees left hands.
// "World" here is ft-hands' head frame (track/calib.h).
#pragma once

#include "calib.h"
#include "geom.h"

#include <array>
#include <cstdint>
#include <string>

namespace quest {

// geom.h's vector operators (Mat4's operator* below would hide them in here)
using ::operator*;
using ::operator+;
using ::operator-;

constexpr int kJoints = 22;     // 20 finger joints (4 a digit, thumb first) and 2 wrist joints (always 0)
constexpr int kLandmarks = 21;  // their order: 5 tips, wrist, thumb 2, index 3, middle 3, ring 3, pinky 3
constexpr int kCrop = 96;

// 4x4 transform, row-major; it may include a mirror.
struct Mat4 {
    double m[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
    static Mat4 scale(double sx, double sy, double sz);
    V3 apply(V3 p) const;    // a point
    V3 rotate(V3 v) const;   // a direction (the upper 3x3)
    double det3() const;
    Mat4 inverse() const;    // affine inverse
    void to_floats(float *out) const;
};
Mat4 operator*(const Mat4 &a, const Mat4 &b);

// The rotation and translation taking FROM[i] onto TO[i] best (no mirror, unweighted).
Mat4 procrustes(const V3 *from, const V3 *to, int n);

using Points = std::array<V3, kLandmarks>;
using Angles = std::array<float, kJoints>;

struct Skeleton {
    std::array<V3, kJoints> axes{}, rest{};   // joint rotation axes, joint rest positions (metres)
    Points landmark_rest{};
    std::array<std::array<int, 3>, kLandmarks> bone_index{};
    std::array<std::array<float, 3>, kLandmarks> bone_weight{};
    std::array<std::array<float, 2>, kJoints> limits{};
    std::array<V3, 7> wrist_rigid{};          // what the network's wrist output is fitted to

    // hand_model.json as UmeFrame's model build writes it (metres).
    bool load(const std::string &path, std::string &err);
    Skeleton scaled(double s) const;          // a hand S times the size (wrist_rigid stays, as theirs)
    Points skin(const Angles &angles, const Mat4 &wrist) const;   // landmarks, their order
    Angles neutral() const;                   // halfway between the joint limits
    V3 thumb_base(const Mat4 &wrist) const { return wrist.apply(rest[0]); }
};

// Their landmarks -> MediaPipe's 21 (ft-hands' order: wrist, thumb CMC MCP IP tip, then 4 a finger).
Points to_mediapipe(const Points &ume, V3 thumb_base);

// The wrist transform putting the skeleton's open palm onto MediaPipe-order landmarks; a right hand's includes the
// mirror.
Mat4 wrist_from_mediapipe(const Skeleton &skel, const V3 *mp, bool right);

// CAM's pose as a transform (camera -> head).
Mat4 head_from_camera(const Camera &cam);

// How many of the points (head frame) land in CAM's image.
int visible_points(const Camera &cam, const V3 *pts, int n);

struct CropCamera {
    Mat4 world_to_eye;        // head frame -> crop eye (metres), with the mirror for a right hand
    double f = 0, c = (kCrop - 1) / 2.0;
};

// A crop camera at CAM's centre looking at the points' bounding-box centre, rolled so UP (head frame) is up in the
// crop, zoomed so every point fits, then times FOCAL_MUL. False if it can't be made.
bool make_crop(const Camera &cam, const V3 *pts, int n, bool mirror, V3 up, double focal_mul, CropCamera &out);

// The crop's pixels from CAM's image: bilinear, 0-1, 0 outside the image. OUT: kCrop x kCrop floats.
void warp_crop(const Camera &cam, const CropCamera &crop, const uint8_t *image, int width, int height, int stride,
               float *out);
// The same as bytes, 0-255 rounded (the NPU backbone's input: track/questfeatures.h).
void warp_crop(const Camera &cam, const CropCamera &crop, const uint8_t *image, int width, int height, int stride,
               uint8_t *out);

}  // namespace quest
