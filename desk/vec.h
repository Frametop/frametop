// The desk keyboard's vectors (metres in the room, or millimetres on the keyboard).
#pragma once

#include <array>
#include <cmath>

namespace desk {

struct Vec3 {
    float x = 0, y = 0, z = 0;
};
inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float length(Vec3 a) { return std::sqrt(dot(a, a)); }
inline Vec3 cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

// A hand's points, in the order of hands/include/fh_desk.h
enum Point { kThumbTip = 0, kIndexTip = 1, kMiddleTip = 2, kLittleTip = 4, kWrist = 5, kIndexKnuckle = 8, kLittleKnuckle = 17, kPalm = 20 };
constexpr int kPoints = 21, kDigits = 5, kFeatures = 128;
using HandPoints = std::array<Vec3, kPoints>;

// One hand this frame, in the room.
struct Hand {
    bool seen = false;
    HandPoints pts{};
    float confidence = 0;               // 0: the hand model was unsure of it
    std::array<float, kFeatures> features{};
};

}  // namespace desk
