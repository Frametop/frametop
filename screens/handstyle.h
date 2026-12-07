// The rendered hands' looks (HANDS_VIEW_STYLE): the colours and opacities ft-handview's second pass
// paints a hand with (kRimFs, and the robot's kRobotRimFs), and which fingertips glow and how far.
//
// ghost: light and see-through, glowing white toward its edges and at the fingertips. solid: a
// matte light hand lit from above, with a soft cool rim light, over anything. quest: the look of
// the Quest's own hands, as Meta's design guidance describes it: a fill blended between two dark
// greys by how squarely it faces you, a little see-through, a translucent light grey outline,
// both fading out toward the wrist, and the thumb and index finger turning light blue, outline
// too, as they close into a pinch. The robot: ghost (and quest), pale see-through shells over
// darker joints, the accents glowing nearly solid; solid, matte ceramic white shells and dark grey
// metal joints with cyan accents.
//
// The glove looks (galaxy, cosmos, nebula, blackhole, celestial, milkyway, rainbow, neon, chrome,
// xray, anime, ninja: handgloves.h) colour a hand model in its body pass instead; the robot and the
// capsules keep ghost's look under them (the numbers here are ghost's).
//
// No GPU or SteamVR calls here (tests use it).
#pragma once

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

namespace handstyle {

struct Style {
    const char *name;
    float base[3], shade, body, fres, rimPow, glow[3], tip;
    // the robot (kRobotRimFs): its shells', joints' and accents' colours, each material's opacity
    // (shell, joint, accent, line), and how much the shells and the joints shine
    float shell[3], dark[3], accent[3], opacity[4], shine[2];
    // the fingertips' glow: its colour, and how far from a tip it reaches (m); pinch: only the
    // thumb's and the index finger's, by how near they are to each other
    float tint[3], reach;
    bool pinch;
    // the drawn outline round the hand: its colour and opacity (0: none), and its width in texels
    // of a 320 px eye
    float line[4], lineW;
    // a glove look (handgloves::kNames's index), or -1
    int glove;
};

// ghost's numbers after the name, for the glove looks' robot and capsules
#define HANDSTYLE_GHOST                                                                                    \
    {0.84f, 0.88f, 0.95f}, 0.30f, 0.30f, 0.90f, 2.2f, {1, 1, 1}, 0.30f, {0.86f, 0.92f, 1}, {0.30f, 0.36f, 0.44f}, \
        {0.35f, 0.90f, 1}, {0.30f, 0.50f, 0.95f, 0.50f}, {0.25f, 0.35f}, {1, 1, 1}, 0.016f, false, {0, 0, 0, 0}, 0

inline constexpr Style kStyles[] = {
    {"ghost", {0.84f, 0.88f, 0.95f}, 0.30f, 0.30f, 0.90f, 2.2f, {1, 1, 1}, 0.30f,
     {0.86f, 0.92f, 1}, {0.30f, 0.36f, 0.44f}, {0.35f, 0.90f, 1}, {0.30f, 0.50f, 0.95f, 0.50f}, {0.25f, 0.35f},
     {1, 1, 1}, 0.016f, false, {0, 0, 0, 0}, 0, -1},
    {"solid", {0.82f, 0.83f, 0.86f}, 0.45f, 0.96f, 0.55f, 2.6f, {0.85f, 0.93f, 1}, 0.12f,
     {0.93f, 0.94f, 0.95f}, {0.15f, 0.16f, 0.18f}, {0.30f, 0.88f, 1}, {0.97f, 0.98f, 1, 0.97f}, {0.22f, 0.50f},
     {0.85f, 0.93f, 1}, 0.016f, false, {0, 0, 0, 0}, 0, -1},
    {"quest", {0.13f, 0.14f, 0.16f}, 0.20f, 0.80f, 0.80f, 1.6f, {0.34f, 0.35f, 0.38f}, 1.0f,
     {0.86f, 0.92f, 1}, {0.30f, 0.36f, 0.44f}, {0.35f, 0.90f, 1}, {0.30f, 0.50f, 0.95f, 0.50f}, {0.25f, 0.35f},
     {0.55f, 0.82f, 1}, 0.035f, true, {0.80f, 0.81f, 0.84f, 0.75f}, 2.0f, -1},
    {"galaxy", HANDSTYLE_GHOST, 0},
    {"cosmos", HANDSTYLE_GHOST, 1},
    {"nebula", HANDSTYLE_GHOST, 2},
    {"blackhole", HANDSTYLE_GHOST, 3},
    {"celestial", HANDSTYLE_GHOST, 4},
    {"milkyway", HANDSTYLE_GHOST, 5},
    {"rainbow", HANDSTYLE_GHOST, 6},
    {"neon", HANDSTYLE_GHOST, 7},
    {"chrome", HANDSTYLE_GHOST, 8},
    {"xray", HANDSTYLE_GHOST, 9},
    {"anime", HANDSTYLE_GHOST, 10},
    {"ninja", HANDSTYLE_GHOST, 11},
};
#undef HANDSTYLE_GHOST

inline const Style *Find(const char *name) {
    for (const Style &s : kStyles)
        if (!std::strcmp(s.name, name)) return &s;
    return nullptr;
}

// Every look's name, | between (the log's and the command's help).
inline std::string Names() {
    std::string s;
    for (const Style &st : kStyles) s += std::string(s.empty() ? "" : "|") + st.name;
    return s;
}

// A pinch's glow, 0..1: none with the thumb's and index finger's tips this far apart (m) or more,
// all of it this close; and only with the index finger out: its tip at least kCurled of the palm's
// length (the wrist to the middle knuckle) from its knuckle, as in a pinch, not folded into a fist
// (where the thumb lies against it too).
constexpr float kPinchOpen = 0.06f, kPinchShut = 0.015f, kCurled = 0.5f, kOut = 0.65f;

// The fingertips as the body pass takes them: where each is (thumb first, x y z each), how much
// it glows, and how far the glow reaches.
struct Tips {
    float at[15];
    float weight[5];
    float reach;
};

inline float Distance(const float a[3], const float b[3]) {
    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

// 0 at or below `lo`, 1 at or above `hi`, eased between; 0 for what isn't a number.
inline float Ease(float x, float lo, float hi) {
    if (!std::isfinite(x)) return 0.0f;
    const float k = std::clamp((x - lo) / (hi - lo), 0.0f, 1.0f);
    return k * k * (3 - 2 * k);
}

// `p`: the hand's 21 points, MediaPipe's order (the wrist, then each finger's four, thumb first).
inline Tips TipsFor(const Style &st, const float p[21][3]) {
    Tips t{};
    for (int f = 0; f < 5; ++f)
        for (int i = 0; i < 3; ++i) t.at[3 * f + i] = p[4 + 4 * f][i];
    t.reach = st.reach;
    std::fill(t.weight, t.weight + 5, st.pinch ? 0.0f : 1.0f);
    if (st.pinch) {
        const float palm = Distance(p[0], p[9]);
        const float out = palm > 1e-4f ? Distance(p[5], p[8]) / palm : 0.0f;
        t.weight[0] = t.weight[1] = Ease(-Distance(p[4], p[8]), -kPinchOpen, -kPinchShut) * Ease(out, kCurled, kOut);
    }
    return t;
}

}  // namespace handstyle
