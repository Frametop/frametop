#include "output/steamvr_skeleton.h"

#include <algorithm>
#include <cmath>

namespace fht {
namespace {

Quat conj(Quat q) { return {q.w, -q.x, -q.y, -q.z}; }

// SteamVR bone -> OpenXR joint (for bones 1..25).
Joint source_joint(int bone) {
    if (bone == 1) return Joint::Wrist;
    if (bone >= 2 && bone <= 5) return static_cast<Joint>(static_cast<int>(Joint::ThumbMetacarpal) + bone - 2);
    // 6..25: four fingers x five bones, same order as OpenXR
    int f = (bone - 6) / 5, k = (bone - 6) % 5;
    return static_cast<Joint>(static_cast<int>(Joint::IndexMetacarpal) + f * 5 + k);
}

// Aux bone -> the finger's last knuckle (distal joint) it copies.
Joint aux_source(int bone) {
    switch (bone) {
        case 26: return Joint::ThumbDistal;
        case 27: return Joint::IndexDistal;
        case 28: return Joint::MiddleDistal;
        case 29: return Joint::RingDistal;
        default: return Joint::LittleDistal;
    }
}

// SteamVR's reference right hand (Valve's skeleton, as shipped in OpenGloves' glove_anim.glb, MIT): each finger
// base's offset from the wrist (bones 2, 6, 11, 16, 21; the left hand mirrors x) and every other bone's length.
struct RefBone {
    float x, y, z;  // metacarpal base offset (right hand); for chain bones only `x` is used, as the length
};
const RefBone kRef[26] = {
    {0, 0, 0}, {0, 0, 0},
    {0.012083f, 0.028070f, 0.025050f}, {0.040406f, 0, 0}, {0.032517f, 0, 0}, {0.030464f, 0, 0},                  // thumb
    {-0.000632f, 0.026866f, 0.015002f}, {0.074372f, 0, 0}, {0.043930f, 0, 0}, {0.028695f, 0, 0}, {0.022821f, 0, 0},     // index
    {-0.002177f, 0.007120f, 0.016319f}, {0.070964f, 0, 0}, {0.043108f, 0, 0}, {0.033266f, 0, 0}, {0.025892f, 0, 0},     // middle
    {-0.000513f, -0.006545f, 0.016348f}, {0.065904f, 0, 0}, {0.040697f, 0, 0}, {0.028747f, 0, 0}, {0.022430f, 0, 0},    // ring
    {0.002478f, -0.018981f, 0.015214f}, {0.062942f, 0, 0}, {0.030220f, 0, 0}, {0.018187f, 0, 0}, {0.018018f, 0, 0},     // little
};
// The reference hand's metacarpal rotations (relative to the wrist; right hand; glTF node rotations of
// REF:finger_<f>_meta_r). Valve's palm is arched: the index and little metacarpals are rolled ~16-17 degrees against
// a flat palm, and the glove meshes are skinned to that.
const Quat kRefMetaRot[4] = {
    {-0.421978771686554f, 0.644251465797424f, -0.422133147716522f, -0.478202432394028f},  // index (bone 6)
    {0.541276454925537f, -0.546723008155823f, 0.460749059915543f, 0.442520171403885f},    // middle (11)
    {0.550143480300903f, -0.516692221164703f, 0.429887890815735f, 0.495547860860825f},    // ring (16)
    {0.523940026760101f, -0.526918232440948f, 0.326740354299545f, 0.584024608135223f},    // little (21)
};
// The reference hand's finger bone rotations past the palm (relative to the bone before; right hand; glTF node
// rotations of REF:finger_<f>_<0..2>_r), index, middle, ring, little.
const Quat kRefFingerRot[12] = {
    {0.995332f, 0.007007f, -0.039124f, 0.087949f},   {0.997891f, 0.045808f, 0.002142f, -0.045943f},
    {0.999649f, 0.001850f, -0.022782f, -0.013409f},  {0.980294f, -0.167261f, -0.078959f, 0.069368f},
    {0.997947f, 0.018493f, 0.013192f, 0.059886f},    {0.997394f, -0.003328f, -0.028225f, -0.066315f},
    {0.990420f, -0.058696f, -0.101820f, 0.072495f},  {0.999545f, -0.002240f, 0.000004f, 0.030081f},
    {0.999102f, -0.000721f, -0.012693f, 0.040420f},  {0.986609f, -0.059615f, -0.135163f, 0.069132f},
    {0.994317f, 0.001896f, -0.000132f, 0.106446f},   {0.995931f, -0.002010f, -0.052079f, -0.073526f},
};
}  // namespace

float steamvr_reference_scale(const HandState& hand) {
    // Index and middle finger phalanges (knuckle to tip), tracked vs the reference hand.
    auto chain = [&](Joint first) {
        int a = static_cast<int>(first);
        float l = 0;
        for (int k = 0; k < 3; ++k) l += distance(hand.joints[a + k].pose.position, hand.joints[a + k + 1].pose.position);
        return l;
    };
    float tracked = chain(Joint::IndexProximal) + chain(Joint::MiddleProximal);
    const float ref = (0.043930f + 0.028695f + 0.022821f) + (0.043108f + 0.033266f + 0.025892f);
    return tracked / ref;
}

namespace {
bool is_metacarpal(int b) { return b == 2 || b == 6 || b == 11 || b == 16 || b == 21; }
// The finger's last knuckle each aux bone copies (SteamVR bone index).
int aux_bone_source(int aux) { return aux == 26 ? 4 : 9 + (aux - 27) * 5; }

// Shortest rotation taking unit vector a onto unit vector b.
Quat from_to(Vec3 a, Vec3 b) {
    float d = dot(a, b);
    if (d < -0.9999f) return {0, 1, 0, 0};  // opposite: any half turn (never happens for a small re-aim)
    Vec3 c = cross(a, b);
    Quat q{1 + d, c.x, c.y, c.z};
    float n = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
    return {q.w / n, q.x / n, q.y / n, q.z / n};
}

BoneTransform relative(const BoneTransform& parent, const BoneTransform& child) {
    Quat pinv = conj(parent.orientation);
    return {rotate(pinv, child.position - parent.position), pinv * child.orientation};
}

}  // namespace

// Move palm bone m's wrist end to `base`, turned to point at `knuckle` and stretched to reach it; the bone after it
// keeps its place and its turn in the room (positions in the wrist's frame).
static void reaim(std::array<BoneTransform, kSteamVRBoneCount>& local, int m, Vec3 base, Vec3 knuckle, float mirror) {
    Vec3 old_dir = normalize(rotate(local[m].orientation, local[m + 1].position), {0, 0, 0});
    Vec3 new_dir = normalize(knuckle - base, old_dir);
    if (length(old_dir) < 0.5f || length(knuckle - base) < 1e-4f) return;
    Quat before = local[m].orientation;
    local[m].orientation = from_to(old_dir, new_dir) * before;
    local[m + 1].orientation = conj(local[m].orientation) * before * local[m + 1].orientation;
    local[m + 1].position = normalize(local[m + 1].position, {-mirror, 0, 0}) * length(knuckle - base);
    local[m].position = base;
}

// Normalized lerp between two rotations (shortest way), t = 0..1; `b` need not be unit length.
static Quat nlerp(const Quat& a, Quat b, float t) {
    if (a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z < 0) b = {-b.w, -b.x, -b.y, -b.z};
    float bn = std::sqrt(b.w * b.w + b.x * b.x + b.y * b.y + b.z * b.z);
    if (bn < 1e-9f) return a;
    b = {b.w / bn, b.x / bn, b.y / bn, b.z / bn};
    Quat q{a.w + (b.w - a.w) * t, a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
    float n = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
    return n > 1e-6f ? Quat{q.w / n, q.x / n, q.y / n, q.z / n} : a;
}

int steamvr_bone_parent(int bone) {
    if (bone <= 0) return -1;
    if (bone == 1 || bone >= 26) return 0;            // wrist and aux bones hang off the root
    if (bone == 2 || bone == 6 || bone == 11 || bone == 16 || bone == 21) return 1;  // metacarpals
    return bone - 1;
}

SkeletonFix default_skeleton_fix(Side side) {
    // SteamVR's bone frames, as a fixed change of frame from OpenXR's (frame_steamvr = frame_openxr * fix).
    // Derived from ALVR's OpenXR -> SteamVR conversion (MIT, alvr/server_openvr/src/tracking.rs); its wrist, finger
    // and aux corrections reduce to these and agree with each other (see upstream UmeFrame driver notes).
    const float h = 0.70710678f;
    if (side == Side::Left) return {/*wrist*/ {0, h, h, 0}, /*finger*/ {0, h, 0, -h}};
    return {/*wrist*/ {0, h, -h, 0}, /*finger*/ {h, 0, -h, 0}};
}

std::array<BoneTransform, kSteamVRBoneCount> to_steamvr_skeleton(const HandState& hand, const Pose& device_pose,
                                                                 const SkeletonFix& fix) {
    std::array<BoneTransform, kSteamVRBoneCount> device_space{};  // bone poses in the device frame
    const BoneTransform device{device_pose.position, device_pose.orientation};

    auto joint_in_device = [&](Joint j, const Quat& f) {
        const Pose& p = hand.joints[static_cast<int>(j)].pose;
        BoneTransform b = relative(device, {p.position, p.orientation});
        b.orientation = b.orientation * f;
        return b;
    };

    device_space[0] = {{0, 0, 0}, {}};
    for (int b = 1; b <= 25; ++b) device_space[b] = joint_in_device(source_joint(b), b == 1 ? fix.wrist : fix.finger);
    for (int b = 26; b <= 30; ++b) device_space[b] = joint_in_device(aux_source(b), fix.finger);

    std::array<BoneTransform, kSteamVRBoneCount> local{};
    local[0] = device_space[0];
    for (int b = 1; b < kSteamVRBoneCount; ++b)
        local[b] = relative(device_space[steamvr_bone_parent(b)], device_space[b]);
    const auto tracked = local;  // the hand as tracked, before any re-proportioning
    if (fix.reference_lengths) {
        const float mirror = hand.side == Side::Left ? -1.0f : 1.0f, k = fix.reference_scale;
        Vec3 thumb_knuckle{0, 0, 0};
        for (int b = 2; b <= 25; ++b) {
            if (is_metacarpal(b)) {
                // The tracker aims each metacarpal from a base near the middle of the wrist; the reference base
                // sits further out to the side. Moving the base without re-aiming would count the spread twice
                // (a too-wide hand), so turn the bone to point from the new base at the tracked knuckle.
                Vec3 tracked_knuckle = local[b].position + rotate(local[b].orientation, local[b + 1].position);
                if (b == 2) thumb_knuckle = tracked_knuckle;
                Vec3 base = Vec3{kRef[b].x * mirror, kRef[b].y, kRef[b].z} * k;
                Vec3 old_dir = normalize(rotate(local[b].orientation, local[b + 1].position), {0, 0, 0});
                Vec3 new_dir = normalize(tracked_knuckle - base, old_dir);
                // Valve's rest rotation of a finger metacarpal (b = 6, 11, 16, 21). Left hand: mirror across x, then a
                // half turn about the bone; SteamVR's left bone frames aren't the plain mirror of the right ones (their
                // y and z point the other way), so without it the left palm bones turned ~165-180 degrees (The Lab).
                auto ref_rot = [&](int bone) {
                    Quat r = kRefMetaRot[(bone - 6) / 5];
                    return hand.side == Side::Left ? Quat{r.w, r.x, -r.y, -r.z} * Quat{0, 1, 0, 0} : r;
                };
                auto ref_dir = [&](int bone) { return rotate(ref_rot(bone), Vec3{-mirror, 0, 0}); };
                Quat ref{};
                if (b != 2) {
                    ref = ref_rot(b);
                    // palm_shape: take a share (1 = all) of Valve's rest palm curve, i.e. how far each palm bone tilts
                    // towards the palm. Only that tilt: the tracked spread and length stay (a full blend of the
                    // direction also fanned the fingers out and pulled them back, Minty).
                    float shape = b >= 16 ? fix.palm_shape_outer : fix.palm_shape;  // ring and little: the outer side
                    if (shape != 0) {
                        Vec3 n = normalize(cross(ref_dir(11), ref_dir(6) - ref_dir(21)), {0, 1, 0});  // palm normal
                        float e_t = std::asin(std::clamp(dot(new_dir, n), -1.0f, 1.0f));
                        float e_r = std::asin(std::clamp(dot(ref_dir(b), n), -1.0f, 1.0f));
                        float e = e_t + shape * (e_r - e_t);
                        Vec3 flat = normalize(new_dir - n * dot(new_dir, n), new_dir);
                        new_dir = flat * std::cos(e) + n * std::sin(e);
                    }
                }
                if (length(old_dir) > 0.5f) {
                    Quat before = local[b].orientation;
                    local[b].orientation = from_to(old_dir, new_dir) * before;  // the tracker's roll (a flat palm)
                    if (b != 2 && fix.palm_roll != 0) {
                        // Finger metacarpals: roll about the bone by a share of the difference between Valve's rest
                        // rotation (its arched palm; index and little ~16-17 degrees) and the tracker's flat palm,
                        // which twisted the glove's upper palm plates (The Lab).
                        Quat aimed_ref = from_to(rotate(ref, Vec3{-mirror, 0, 0}), new_dir) * ref;
                        Vec3 u = rotate(local[b].orientation, Vec3{0, 1, 0}), v = rotate(aimed_ref, Vec3{0, 1, 0});
                        u = u - new_dir * dot(u, new_dir);
                        v = v - new_dir * dot(v, new_dir);
                        float ang = std::atan2(dot(cross(u, v), new_dir), dot(u, v)) * fix.palm_roll;
                        Quat roll{std::cos(ang / 2), new_dir.x * std::sin(ang / 2), new_dir.y * std::sin(ang / 2),
                                  new_dir.z * std::sin(ang / 2)};
                        local[b].orientation = roll * local[b].orientation;
                    }
                    // Keep the finger itself pointing where it was tracked (only the palm bone turns).
                    local[b + 1].orientation = conj(local[b].orientation) * before * local[b + 1].orientation;
                }
                local[b].position = base;
                float keep = std::clamp(fix.palm_keep_knuckles, 0.0f, 1.0f);
                if (b != 2 && keep > 0) {
                    // The knuckle at the tracked one: the palm bone's reference length back along its (tilted)
                    // direction gives its wrist end. Same lengths as the chain branch below sets for bone b + 1.
                    // Between 0 and 1: the wrist end partway, the knuckle between Valve's curve and the tracked one.
                    float len = kRef[b + 1].x * k * (b + 1 >= 7 ? fix.finger_length : 1.0f);
                    local[b].position = lerp(base, tracked_knuckle - new_dir * len, keep);
                }
            } else {
                // Keep our direction (bones point along their parent's axis anyway), take the reference length.
                float len = length(local[b].position);
                Vec3 dir = len > 1e-6f ? local[b].position * (1.0f / len) : Vec3{-mirror, 0, 0};
                // Fingers (not the thumb) by finger_length on top (Minty: fingers sat a little short of her real ones).
                float fl = b >= 7 ? fix.finger_length : 1.0f;
                local[b].position = dir * (kRef[b].x * k * fl);
            }
        }
        // The thumb's knuckle at the tracked one too: its palm bone keeps Valve's base and stretches to reach it.
        if (fix.palm_keep_knuckles > 0) {
            Vec3 now = local[2].position + rotate(local[2].orientation, local[3].position);
            reaim(local, 2, local[2].position, lerp(now, thumb_knuckle, std::clamp(fix.palm_keep_knuckles, 0.0f, 1.0f)),
                  mirror);
        }
        // finger_twist_fit: each finger bone (past the palm) keeps its direction but takes Valve's rest twist about
        // its own length, relative to the bone before it. The tracker can't see a finger bone's twist (it's inferred
        // from joint positions); glove meshes are built for Valve's (its middle finger's first bone sits ~19 degrees
        // turned against its palm bone). Each bone's children keep their place and turn in the room.
        float tf = std::clamp(fix.finger_twist_fit, 0.0f, 1.0f);
        if (tf > 0) {
            const Vec3 axis{-mirror, 0, 0};  // a bone's length, in its own frame
            for (int f = 0; f < 4; ++f)
                for (int j = 0; j < 3; ++j) {
                    int b = 7 + 5 * f + j;
                    Quat r = kRefFingerRot[3 * f + j];  // left hands: the same (see the palm bones' mirror note)
                    Quat q = local[b].orientation;
                    Quat want = from_to(rotate(r, axis), rotate(q, axis)) * r;  // q's direction, Valve's twist
                    Quat q2 = nlerp(q, want, tf);
                    local[b + 1].orientation = conj(q2) * q * local[b + 1].orientation;
                    local[b + 1].position = rotate(conj(q2) * q, local[b + 1].position);
                    local[b].orientation = q2;
                }
        }
        // Aux bones copy each finger's last knuckle: rebuild them from the re-proportioned chain.
        auto chained = chain_to_device_space(local);
        for (int b = 26; b <= 30; ++b) local[b] = chained[aux_bone_source(b)];
        // tracked_blend: part of the way back to the tracked hand, bone by bone.
        float t = std::clamp(fix.tracked_blend, 0.0f, 1.0f);
        if (t > 0) {
            for (int b = 1; b < kSteamVRBoneCount; ++b) {
                local[b].position = lerp(local[b].position, tracked[b].position, t);
                local[b].orientation = nlerp(local[b].orientation, tracked[b].orientation, t);
            }
        }
    }
    // wrist_fit: turn the wrist bone by the average difference between our palm bones (as seen from the wrist)
    // and Valve's rest ones, then re-express the palm bones in it so they stay where they are in the room.
    fix.wrist_fit_deg = 0;
    float wf = std::clamp(fix.wrist_fit, 0.0f, 1.0f);
    if (wf > 0) {
        Quat sum{0, 0, 0, 0};
        for (int m : {6, 11, 16, 21}) {
            Quat r = kRefMetaRot[(m - 6) / 5];
            if (hand.side == Side::Left) r = Quat{r.w, r.x, -r.y, -r.z} * Quat{0, 1, 0, 0};
            Quat d = local[m].orientation * conj(r);  // our palm bone vs Valve's, in the wrist's frame
            if (sum.w * d.w + sum.x * d.x + sum.y * d.y + sum.z * d.z < 0) d = {-d.w, -d.x, -d.y, -d.z};
            sum = {sum.w + d.w, sum.x + d.x, sum.y + d.y, sum.z + d.z};
        }
        Quat delta = nlerp(Quat{}, sum, wf);
        fix.wrist_fit_deg = 2.0f * std::acos(std::clamp(std::fabs(delta.w), 0.0f, 1.0f)) * 57.29578f;
        local[1].orientation = local[1].orientation * delta;
        for (int c : {2, 6, 11, 16, 21}) {
            local[c].orientation = conj(delta) * local[c].orientation;
            local[c].position = rotate(conj(delta), local[c].position);
        }
    }
    // wrist_fit_position: move the wrist bone so the four finger palm bones start, on average, where they do from
    // Valve's wrist (level with it along the hand, ~16 mm off it through the hand's thickness), everything else staying
    // where it is in the room. The tracker's wrist point sits at the base of the palm; Valve's inside the wrist.
    fix.wrist_fit_mm = 0;
    float wp = std::clamp(fix.wrist_fit_position, 0.0f, 1.0f);
    if (wp > 0) {
        const float mirror = hand.side == Side::Left ? -1.0f : 1.0f, k = fix.reference_scale;
        Vec3 ours{0, 0, 0}, valve{0, 0, 0};
        for (int m : {6, 11, 16, 21}) {
            ours = ours + local[m].position * 0.25f;
            valve = valve + Vec3{kRef[m].x * mirror, kRef[m].y, kRef[m].z} * (0.25f * k);
        }
        Vec3 o = (ours - valve) * wp;  // in the wrist's frame
        fix.wrist_fit_mm = length(o) * 1000.0f;
        local[1].position = local[1].position + rotate(local[1].orientation, o);
        for (int c : {2, 6, 11, 16, 21}) local[c].position = local[c].position - o;
    }
    // wrist_turn (degrees): turn the wrist bone by hand on top of the fits: tilt (its fingers end towards the back of the
    // hand), turn (towards the thumb), roll (the back of the hand towards the thumb). Everything else stays put.
    if (fix.wrist_turn_deg.x != 0 || fix.wrist_turn_deg.y != 0 || fix.wrist_turn_deg.z != 0) {
        auto knuckle_of = [&](int m) { return local[m].position + rotate(local[m].orientation, local[m + 1].position); };
        Vec3 fwd = normalize(knuckle_of(11), {0, 0, -1});  // wrist to the middle knuckle, in the wrist's frame
        Vec3 up = rotate(conj(fix.wrist), Vec3{0, 1, 0});  // OpenXR's +y: out of the back of the hand
        up = normalize(up - fwd * dot(up, fwd), {0, 1, 0});
        Vec3 t = knuckle_of(6) - knuckle_of(21);  // towards the thumb
        t = normalize(t - fwd * dot(t, fwd) - up * dot(t, up), cross(up, fwd));
        auto turn = [](Vec3 axis, float deg) {
            float h = deg * 0.00872665f;  // half the angle, radians
            return Quat{std::cos(h), axis.x * std::sin(h), axis.y * std::sin(h), axis.z * std::sin(h)};
        };
        Quat q = turn(cross(fwd, up), fix.wrist_turn_deg.x) * turn(cross(fwd, t), fix.wrist_turn_deg.y) *
                 turn(cross(up, t), fix.wrist_turn_deg.z);
        local[1].orientation = local[1].orientation * q;
        for (int c : {2, 6, 11, 16, 21}) {
            local[c].orientation = conj(q) * local[c].orientation;
            local[c].position = rotate(conj(q), local[c].position);
        }
    }
    // The wrist fits kept the thumb's palm bone where it was in the room; put its base back at Valve's spot from the
    // (moved) wrist, still reaching its knuckle, so the glove's thumb pad sits where it's built to.
    if (fix.reference_lengths && (fix.wrist_fit > 0 || fix.wrist_fit_position > 0 || fix.wrist_turn_deg.x != 0 ||
                                  fix.wrist_turn_deg.y != 0 || fix.wrist_turn_deg.z != 0)) {
        const float mirror = hand.side == Side::Left ? -1.0f : 1.0f, k = fix.reference_scale;
        Vec3 knuckle = local[2].position + rotate(local[2].orientation, local[3].position);
        reaim(local, 2, Vec3{kRef[2].x * mirror, kRef[2].y, kRef[2].z} * k, knuckle, mirror);
    }
    // palm_<digit>_offset (mm): move that palm bone's wrist end back along the bone (towards the wrist), up (towards
    // the back of the hand) and sideways towards the thumb side, re-aimed at the same knuckle and stretched to reach
    // it, so the digit stays put and only the palm bone (and the glove plate on it) moves. After the wrist fits, so
    // they don't undo it.
    if (fix.reference_lengths) {
    const float mirror = hand.side == Side::Left ? -1.0f : 1.0f;
        auto knuckle_of = [&](int m) { return local[m].position + rotate(local[m].orientation, local[m + 1].position); };
        Vec3 thumbward = knuckle_of(6) - knuckle_of(21);  // little -> index knuckle
        const Vec3* offs[5] = {&fix.palm_thumb_offset_mm, &fix.palm_index_offset_mm, &fix.palm_middle_offset_mm,
                               &fix.palm_ring_offset_mm, &fix.palm_little_offset_mm};
        const int metas[5] = {2, 6, 11, 16, 21};
        for (int d = 0; d < 5; ++d) {
            const int m = metas[d];
            const Vec3& o = *offs[d];
            if (o.x == 0 && o.y == 0 && o.z == 0) continue;
            Vec3 knuckle = knuckle_of(m);
            Vec3 dir = normalize(knuckle - local[m].position, {0, 0, 0});
            if (length(dir) < 0.5f) continue;
            Vec3 up = rotate(conj(fix.wrist), Vec3{0, 1, 0});  // OpenXR's +y: out of the back of the hand
            up = normalize(up - dir * dot(up, dir), {0, 0, 0});
            Vec3 side = thumbward - dir * dot(thumbward, dir) - up * dot(thumbward, up);
            side = normalize(side, {0, 0, 0});
            reaim(local, m, local[m].position + (dir * -o.x + up * o.y + side * o.z) * 0.001f, knuckle, mirror);
        }
    }
    // skeleton_anchor: slide the whole hand (no turning) so one point lands on the tracked hand: the index fingertip,
    // the point between the thumb and index tips, or the five fingertips' average. With Valve's knuckle layout
    // (palm_keep_knuckles below 1) the hand drifts from the real one by the difference in proportions; this picks
    // where it matches.
    if (fix.anchor != SkeletonFix::Anchor::None) {
        auto chained = chain_to_device_space(local);
        auto at = [&](const std::array<BoneTransform, kSteamVRBoneCount>& a) {
            switch (fix.anchor) {
                case SkeletonFix::Anchor::IndexTip: return a[10].position;
                case SkeletonFix::Anchor::Pinch: return (a[5].position + a[10].position) * 0.5f;
                default: return (a[5].position + a[10].position + a[15].position + a[20].position + a[25].position) * 0.2f;
            }
        };
        Vec3 d = at(device_space) - at(chained);  // device frame = the root's
        local[1].position = local[1].position + d;
        for (int b = 26; b <= 30; ++b) local[b].position = local[b].position + d;  // aux bones hang off the root
    }
    return local;
}

Pose index_device_pose(const HandState& hand, const SkeletonFix& fix, Vec3 offset_mm, Vec3 turn_deg) {
    // The wrist bone in an Index controller's frame (right hand; the left mirrors x and flips the rotation's y and z),
    // as OpenGloves converts REF:wrist_r for its emulated Index controllers.
    const bool left = hand.side == Side::Left;
    const Vec3 lp{left ? -0.034038f : 0.034038f, 0.036503f, 0.164722f};
    const Quat lq = left ? Quat{-0.055147f, -0.078608f, -0.920279f, 0.379296f}
                         : Quat{-0.055147f, -0.078608f, 0.920279f, -0.379296f};
    const Pose& w = hand.joints[static_cast<int>(Joint::Wrist)].pose;
    Quat wr = w.orientation * fix.wrist;  // the wrist bone in the room
    Quat r = wr * conj(lq);
    Vec3 pos = w.position - rotate(r, lp);
    pos = pos + rotate(r, offset_mm * 0.001f);
    auto turn = [](Vec3 axis, float deg) {
        float h = deg * 0.00872665f;
        return Quat{std::cos(h), axis.x * std::sin(h), axis.y * std::sin(h), axis.z * std::sin(h)};
    };
    r = r * turn({1, 0, 0}, turn_deg.x) * turn({0, 1, 0}, turn_deg.y) * turn({0, 0, 1}, turn_deg.z);
    return {pos, r};
}

void thumb_frames_from_bend(HandState& hs, ThumbAxis& st) {
    const Joint J[4] = {Joint::ThumbMetacarpal, Joint::ThumbProximal, Joint::ThumbDistal, Joint::ThumbTip};
    Vec3 p[4];
    for (int k = 0; k < 4; ++k) p[k] = hs.joints[static_cast<int>(J[k])].pose.position;
    Vec3 d0 = p[1] - p[0], d1 = p[2] - p[1], d2 = p[3] - p[2];
    Quat wq = hs.joints[static_cast<int>(Joint::Wrist)].pose.orientation;
    Vec3 n = cross(d0, d1) + cross(d1, d2);
    float scale = length(d0) * length(d1) + length(d1) * length(d2);
    // A clear bend (over ~15 degrees) defines the axis; a straight thumb keeps the last one. Never flip its sign
    // (a thumb bent slightly backwards), and blend gently so the frames don't twitch.
    if (scale > 1e-8f && length(n) > 0.25f * scale) {
        Vec3 axis = rotate(conj(wq), normalize(-n, {1, 0, 0}));
        if (!st.have || dot(axis, st.local) > 0) {
            st.local = st.have ? normalize(st.local * 0.7f + axis * 0.3f, axis) : axis;
            st.have = true;
        }
    }
    if (!st.have) return;  // keep the tracker's frames until the thumb has bent once
    Vec3 x0 = rotate(wq, st.local);
    for (int k = 0; k < 4; ++k) {
        Vec3 dir = k < 3 ? p[k + 1] - p[k] : d2;
        Vec3 z = normalize(-dir, {0, 0, 1});
        Vec3 x = x0 - z * dot(x0, z);
        if (length(x) < 1e-4f) continue;
        x = normalize(x, {1, 0, 0});
        hs.joints[static_cast<int>(J[k])].pose.orientation = quat_from_basis(x, cross(z, x), z);
    }
}

std::array<BoneTransform, kSteamVRBoneCount> chain_to_device_space(
    const std::array<BoneTransform, kSteamVRBoneCount>& local) {
    std::array<BoneTransform, kSteamVRBoneCount> out{};
    out[0] = local[0];
    for (int b = 1; b < kSteamVRBoneCount; ++b) {
        const BoneTransform& p = out[steamvr_bone_parent(b)];
        out[b] = {p.position + rotate(p.orientation, local[b].position), p.orientation * local[b].orientation};
    }
    return out;
}

}  // namespace fht
