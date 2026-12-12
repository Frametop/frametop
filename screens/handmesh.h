// Rendered hands, the CPU side (ft-handview, handview.cpp): a hand's surface from the matte's
// pieces (handcut.h BuildMatte, with no margin: tapered capsules for the finger bones, convex
// pieces for the palm, the thumb's web and the forearm's stub), and where it's drawn.
//
// Each hand is drawn on a square overlay of its own, placed in the room at the hand and turned
// to face the head, side by side (one half per eye, VROverlayFlags_SideBySide_Parallel, as the
// cutouts): each half holds what that eye sees of the hand, projected onto the square from the
// eye. The compositor reprojects a placed overlay for head motion, so the hand stays put in the
// room between updates, and the halves give it depth. Only the hand's motion waits for an update.
//
// No GPU or SteamVR calls here (tests use it).
#pragma once

#include "handcut.h"

#include <cstdint>
#include <vector>

namespace handmesh {

struct Vertex {
    float p[3];      // in the room, metres
    float n[3];      // outward
    float back;      // metres behind the wrist, along the hand (the forearm fades by it)
};

struct Mesh {
    std::vector<Vertex> v;
    std::vector<uint16_t> idx;   // triangles, counterclockwise seen from outside
    size_t hulls = 0;            // Build: its convex pieces' points are v[hulls] on (the capsules' come first)
    void clear() { v.clear(), idx.clear(), hulls = 0; }
};

// How far behind the wrist the forearm's stub goes (m): it has faded out by then (handview.cpp).
constexpr float kStub = 0.11f;

// The hand's surface, true size (the matte with no margin), the forearm's stub ending `stub` m
// behind the wrist. 0: no stub, the surface ends with the palm at the wrist.
// Camera hands supply finger widths and an arm already cut to length (WithArm).
void Build(const handcut::Hand &h, const double headPos[3], Mesh &out, float stub = kStub, const std::array<float, 5> *width = nullptr,
           const handcut::Hull *arm = nullptr);
// A convex hull's triangles, flat shaded (BuildMatte's convex pieces). Adds to out.
void AddHull(const std::vector<std::array<float, 3>> &pts, Mesh &out);
// The convex pieces' corners given one normal each, the mean of the faces' that meet there, for a
// surface drawn fatter along its normals (the camera hands): with each face's own normal the faces
// come apart at the piece's edges, and the gaps show through to nothing.
void RoundHulls(Mesh &m);
// A tapered capsule (round ends of radius ra at a, rb at b). Adds to out.
void AddCapsule(const handcut::Capsule &c, Mesh &out);

// The square a hand is drawn on: pose (+x right, +y up, +z toward the head, the standing
// universe) and size in metres; `distance` from its centre to the middle of the eyes.
struct Quad {
    handcut::Mat pose;
    double size = 0, distance = 0;
    double nearer = 1;   // drawn this much nearer than the hand is, and smaller (handfront.h)
};

// Optional per-eye mapping from the physical surface to its apparent
// position in Room View. Only the hand uses it. The panel stays put.
struct Reprojection {
    handcut::Mat map[2];
    double camera[2][3];
};

// The square through the hand's centre, facing the middle of the eyes, just big enough for
// what either eye sees of the mesh on it (plus `margin` of the size each side), the mesh drawn
// `grow` m fatter (each point moved out along its normal). False when the hand is too close to the
// eyes to draw (within 8 cm) or nothing's left.
bool Place(const Mesh &m, const double eyes[2][3], double margin, Quad &out, double grow = 0, const Reprojection *view = nullptr);

// The eye's projection for drawing onto the square: room -> clip space, the square filling
// the viewport, its top at the top of the buffer (the first row). GL order (column-major).
// Depth runs from `nearM` to `farM` metres along the eye's view of the square.
void EyeMatrix(const Quad &q, const double eye[3], double nearM, double farM, float out[16], const handcut::Mat *map = nullptr);

}  // namespace handmesh
