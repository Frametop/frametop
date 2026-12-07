// Rendered hands from a 3D model, the CPU side (ft-handview, handview.cpp): the skinning matrices
// that pose a model's hand (handmodels.h: WebXR Input Profiles' generic-hand and the others in
// screens/assets/hands, and a person's own, each mapped onto WebXR's 25 joints) like a tracked
// hand (handcut::Hand: 21 joints in MediaPipe's order), and demo hands to try it on.
//
// Each of the model's joints gets a frame, the same way in its bind pose and on the tracked hand:
// its bone's direction (toward the next joint along the finger; a tip takes its last bone's), and
// a roll from the palm: across it (index knuckle to little finger's) for the fingers' first bones
// and the metacarpals, the palm's normal for the thumb's first bone, then each bone after takes its
// parent's sideways axis, as a finger bends about it. The model's metacarpal joints (MediaPipe has
// none) follow the palm: wrist, index and little knuckles. The wrist's frame is the palm's. Same
// rule on both sides: a left hand is drawn with the model's left hand, whose bind pose is a left
// hand's, so nothing needs mirroring.
//
// The model is scaled to the tracked hand: by the palm's size overall, each bone along its length
// to the tracked bone's (within 0.6-1.6 times), and its width and thickness (palm and fingers) to
// the tracked knuckles' span, so a model drawn slimmer or wider than the hand it shows takes that
// hand's build (0.9-1.35 times the palm's scale: a cupped palm's narrower span doesn't thin it).
// GIRTH then thickens every bone round its axis (0.5-2.5), joints left where they are: ft-handview
// passes Fullness (the model's fingers made a real hand's) times HANDS_VIEW_GIRTH (taste, and cover).
// A joint's matrix takes a model point to the
// room: p_tracked + R_tracked S R_bind^T (v - p_bind). The GPU blends up to four per vertex.
//
// No GPU or SteamVR calls here (tests use it).
#pragma once

#include "handcut.h"
#include "handmesh.h"

namespace handskin {

constexpr int kJoints = 25;   // WebXR's: wrist, thumb (4), then 5 for each finger (metacarpal to tip)

// The model's joint for each of MediaPipe's 21 (the metacarpals, 5 10 15 20, have none).
constexpr int kFromMediaPipe[21] = {0, 1, 2, 3, 4, 6, 7, 8, 9, 11, 12, 13, 14, 16, 17, 18, 19, 21, 22, 23, 24};

struct Bones {
    int model = 0;          // handmodels'
    float m[kJoints][12];   // row-major 3x4: model (bind pose) -> room
    float wrist[3];         // the tracked wrist, and the direction from it along the hand
    float fwd[3];
    float scale = 1;        // the palm's size against the model's
    float width = 1;        // ...and across, the knuckles' span against the model's
};

// The skinning matrices for the model's hand of h's side posed as h, each bone GIRTH times as thick.
// False if the hand is degenerate.
bool Pose(int model, const handcut::Hand &h, Bones &out, double girth = 1);

// How much thicker the model's fingers must be to be a real hand's for their knuckles' spacing: a
// finger's first bone is about 0.85 of the spacing wide mid-bone and 0.95 at its joints (adjacent
// fingers touch at the knuckles; hand anthropometry), and a model's, measured on its mesh (each
// vertex taken by the bone it's nearest, so blended weights don't matter; the joints' rings when
// a low-poly mesh has nothing mid-bone), may be thinner or fuller. 0.85-1.4; 1 if the mesh can't
// tell. Worked out once per model, side and generation.
double Fullness(int model, bool right);

// Vertex i of the model (b's) of that side, skinned on the CPU (the bounds, tests). Room, metres.
void Skin(bool right, const Bones &b, int i, float out[3]);
// The model's vertex i in its bind pose, metres.
void BindVertex(int model, bool right, int i, float out[3]);
int Vertices(int model, bool right);

// Every `step`th vertex skinned, as a mesh's points (handmesh::Place's input: where to put the
// hand's square). Normals are left 0.
void Points(bool right, const Bones &b, int step, handmesh::Mesh &out);

// The model's bind pose as a tracked hand (the 21 joints at the model's), for tests.
handcut::Hand BindHand(int model, bool right);

// The tracked hand's own frames, by the rule the models' joints follow (Pose; handrobot.h's
// segments use them): the palm's (d from the wrist to the middle knuckle, x across it from the
// index knuckle to the little finger's), and each bone's (bone b ends at joint b + 1, as
// handcut::Hand::bone): d along it, x the axis it bends about (the palm's x for a finger's first
// bone, the palm's normal for the thumb's metacarpal, then its parent's), the bones from the
// wrist the palm's. y = d x x: out of a right hand's palm (and a left one's back). Nine floats
// each: x, y, d. False if the hand is degenerate.
bool TrackedFrames(const handcut::Hand &h, float palm[9], float bones[20][9]);

// Demo hands (ft-handview --demo and --snapshot): a pose by name, the hand's wrist at `at`, the
// palm facing `palm` and the fingers along `up` (both room directions; up is made square to palm).
// t animates "wave" (a slow open-close and turn). Names: open, fist, pinch, point, spread, wave.
bool DemoPose(const char *name, bool right, const double at[3], const double palm[3], const double up[3], double t,
              handcut::Hand &out);

}  // namespace handskin
