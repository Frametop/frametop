// The room each panel's resize band has past its edges and corners (bandclear.h has the rule and why):
// every tick, where the other panels shown are on each panel's surface, each along the head's lines
// through its outline (bandfootprint.h). A laser starts at a hand, not at the head, so a panel nearer or
// further than this one is a little off on it; the half of a gap each band leaves the other's takes that up. And a laser
// that is on another panel is that panel's: it lights none of this one's edges or corners.
// The grab bar past a panel's edge follows the same rule with its hit area (UpdateBarClear).
#include "vrpanel.h"

#include "bandfootprint.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace ftvr {
namespace {

// The band left over a panel behind, in grips (as the bar's and the glow's sizes: by the panel's size and distance).
constexpr double kThinGrips = 0.5;
// The strip of a bar past the edge, along its panel's edge, that stays the bar's over another panel.
constexpr double kBarKeep = 0.01;

// A ray from `from` through `to` as a laser's pose, its start and its -z (all RayOnSurface reads), and its length.
Mat Ray(const double from[3], const double to[3], double *length) {
    Mat m = Identity();
    const double d[3] = {to[0] - from[0], to[1] - from[1], to[2] - from[2]};
    *length = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    for (int i = 0; i < 3; ++i) m.m[i][3] = float(from[i]), m.m[i][2] = float(*length > 0 ? -d[i] / *length : 0);
    return m;
}

// Panel o on s's surface, as bandclear.h's Others (bandfootprint.h has the rule): along the head's lines.
// `depth`: how much farther o is than s where they meet (NaN: not known), for UpdateBandRoom's `behind`.
void AddFootprint(Screen &s, const Mat &p, const Screen &o, const double eye[3], double *depth) {
    *depth = std::nan("");
    Mat op;
    if (!ScreenPose(o, &op)) return;
    // (o's point cu, cv along the head's line onto s's surface)
    const auto onto = [&](double cu, double cv, double *u, double *v) {
        const Mat c = Mul(op, OnSurface(o, cu, cv, 0));
        const double at[3] = {c.m[0][3], c.m[1][3], c.m[2][3]};
        double far, near;
        const Mat ray = Ray(eye, at, &far);
        return far >= 1e-3 && RayOnSurface(s, p, ray, u, v, &near);
    };
    // (how much farther o is than s's point u, v, along the head's line through it)
    const auto deeper = [&](double u, double v, double *d) {
        const Mat c = Mul(p, OnSurface(s, u, v, 0));
        const double at[3] = {c.m[0][3], c.m[1][3], c.m[2][3]};
        double near, far, ou, ov;
        const Mat ray = Ray(eye, at, &near);
        if (near < 1e-3 || !RayOnSurface(o, op, ray, &ou, &ov, &far)) return false;
        *d = far - near;
        return true;
    };
    // (out as far as anything of s's reaches past its edges: its band, its bar)
    const double reach = std::max(1.0, 10 * s.grip);
    // (a curved one's edges, or any edge on a curved surface, aren't straight there: points along each)
    const int segments = s.curve > 0 || o.curve > 0 ? 4 : 1;
    // (Lock Size, or glued to another as Steam's menu is: it has no handle, so the gap to it is all this one's)
    const bool bandless = o.sizeLocked || o.glueTo >= 0;
    bandclear::Footprint(o.metres / 2, o.heightMetres() / 2, s.metres, s.heightMetres(), reach, segments, bandless,
                         onto, deeper, depth, &s.bandOthers);
}

}  // namespace

void UpdateBandRoom() {
    Mat head;
    // (the head's pose lost a moment: the bands as they were, not every one back over its neighbours)
    if (!DevicePose(vr::k_unTrackedDeviceIndex_Hmd, &head)) return;
    const double eye[3] = {head.m[0][3], head.m[1][3], head.m[2][3]};
    // (i, j): how much farther j is than i where they meet, from i, and which of i's Others are j's
    std::map<std::pair<int, int>, double> depth;
    std::map<std::pair<int, int>, std::pair<size_t, size_t>> pieces;
    for (auto &[i, s] : g_screens) {
        s.bandRoom = {};
        s.bandOthers.clear();
        Mat p;
        if (!s.visible || !ScreenPose(s, &p)) continue;
        for (const auto &[j, o] : g_screens) {
            if (j == i || !o.visible) continue;
            const size_t from = s.bandOthers.size();
            AddFootprint(s, p, o, eye, &depth[{i, j}]);
            pieces[{i, j}] = {from, s.bandOthers.size()};
        }
    }
    // (behind as the two judge it together: never both behind the other, each with a band over it)
    for (const auto &[ij, range] : pieces) {
        const auto back = depth.find({ij.second, ij.first});
        const bool behind = bandclear::Behind(depth[ij], back == depth.end() ? std::nan("") : back->second);
        auto &others = g_screens[ij.first].bandOthers;
        for (size_t k = range.first; k < range.second; ++k) others[k].behind = behind;
    }
    for (auto &[i, s] : g_screens)
        if (s.visible) s.bandRoom = bandclear::Room(s.metres, s.heightMetres(), s.bandOthers, kThinGrips * s.grip);
}

// The bar past its panel's edge hangs over the gap to the next panel, and over that panel's edge when the
// gap is narrower than the bar (barside.h's In has why it stays there). Its hit area is all of it less what
// lies over another panel, so a press there is that panel's; the strip along its own panel's edge stays
// the bar's whatever is under it. Whole while it's held, and inside its edge. The bar's mask takes it
// (SteamVR's lasers), ft-screens' own tests do (OnBarRegion), and the pointer helper is told, as a resize
// handle's (its ray reads no mask).
void UpdateBarClear(Screen &s) {
    if (s.bar == vr::k_ulOverlayHandleInvalid) return;
    const barside::Box box = BarBox(s);
    const bandclear::Rect whole{box.u0, box.u1, box.v0, box.v1};
    std::vector<bandclear::Rect> free{whole};
    if (!BarInside(s) && s.drag == Drag::None && s.barPressMs < 0) {
        const barside::UV out = barside::Outward(s.barSide);
        bandclear::Rect keep = whole;
        if (out.u > 0) keep.u1 = keep.u0 + kBarKeep;
        else if (out.u < 0) keep.u0 = keep.u1 - kBarKeep;
        else if (out.v > 0) keep.v1 = keep.v0 + kBarKeep;
        else keep.v0 = keep.v1 - kBarKeep;
        free = bandclear::Uncovered(whole, s.bandOthers, keep);
    }
    // On the bar's own canvas: x along it, y up across it, each 0..1 (down a side it stands on end, its x
    // running down: barside.h's Roll). In 64ths, so a head that moves a little doesn't repaint it.
    const bool upright = barside::Vertical(s.barSide);
    const double bu = box.u1 - box.u0, bv = box.v1 - box.v0;
    if (bu <= 0 || bv <= 0) return;
    const auto snap = [](double x) { return std::clamp(std::round(x * 64) / 64, 0.0, 1.0); };
    overlayregion::Region region;
    for (const bandclear::Rect &r : free) {
        const double x0 = snap(upright ? (box.v1 - r.v1) / bv : (r.u0 - box.u0) / bu), x1 = snap(upright ? (box.v1 - r.v0) / bv : (r.u1 - box.u0) / bu);
        const double y0 = snap(upright ? (r.u0 - box.u0) / bu : (r.v0 - box.v0) / bv), y1 = snap(upright ? (r.u1 - box.u0) / bu : (r.v1 - box.v0) / bv);
        if (x1 > x0 && y1 > y0 && region.size() < 32) region.push_back({false, x0, y0, x1 - x0, y1 - y0});
    }
    if (region.empty()) region.push_back({false, 0, 0, 1, 1});   // (never none of it: a bar there's no taking hold of)
    // (the mask is in the bar's mouse units, which follow its size: PlaceChrome)
    const double along = std::round((upright ? bv : bu) * 1000), across = std::round((upright ? bu : bv) * 1000);
    // (as it was painted and told, and not due again: nothing to ask SteamVR or the helper this tick)
    const auto same = [](const overlayregion::Primitive &a, const overlayregion::Primitive &b) {
        return a.circle == b.circle && a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
    };
    if (!s.barMaskPainted.empty() && !s.barRegionMessage.empty() && along == s.barMaskAlong && across == s.barMaskAcross &&
        std::equal(region.begin(), region.end(), s.barRegion.begin(), s.barRegion.end(), same) && NowMs() - s.barAnnouncedMs <= 2000)
        return;
    char key[256];
    vr::EVROverlayError keyError;
    vr::VROverlay()->GetOverlayKey(s.bar, key, sizeof key, &keyError);
    if (keyError != vr::VROverlayError_None) return;
    const std::string message = overlayregion::Encode(key, region);
    char scale[64];
    std::snprintf(scale, sizeof scale, " %.0fx%.0f", along, across);
    if (message + scale != s.barMaskPainted) {
        std::vector<vr::VROverlayIntersectionMaskPrimitive_t> mask;
        for (const auto &p : region) {
            const auto image = overlayregion::TopLeft(p);
            vr::VROverlayIntersectionMaskPrimitive_t m{};
            m.m_nPrimitiveType = vr::OverlayIntersectionPrimitiveType_Rectangle;
            m.m_Primitive.m_Rectangle = {float(image.x * along), float(image.y * across), float(image.w * along), float(image.h * across)};
            mask.push_back(m);
        }
        const auto err = vr::VROverlay()->SetOverlayIntersectionMask(s.bar, mask.data(), uint32_t(mask.size()));
        if (err != vr::VROverlayError_None) {
            std::fprintf(stderr, "bar mask: %s\n", vr::VROverlay()->GetOverlayErrorNameFromEnum(err));
            return;
        }
        const bool cut = !overlayregion::FullRectangle(region), was = !s.barRegion.empty() && !overlayregion::FullRectangle(s.barRegion);
        if (cut != was)
            std::printf("screen %d: its bar %s\n", ScreenIndexOf(s) + 1,
                        cut ? "gives up the part of its hit area over another panel" : "has all of its hit area again");
        s.barMaskPainted = message + scale, s.barRegion = region, s.barMaskAlong = along, s.barMaskAcross = across;
    }
    if (message != s.barRegionMessage || NowMs() - s.barAnnouncedMs > 2000) {   // (again every 2 s: the helper restarted, or lost it)
        s.barRegionMessage = message, s.barAnnouncedMs = NowMs();
        SendPointer(message);
    }
}

bool OnBarRegion(const Screen &s, double x, double y) { return s.barRegion.empty() || overlayregion::Contains(s.barRegion, x, y); }

bool LaserOnOther(const Screen &s, const Mat &p, const Mat &laser) {
    double u, v, own = 1e9;
    const bool onOwn = RayOnSurface(s, p, laser, &u, &v, &own) && std::fabs(u) <= s.metres / 2 && std::fabs(v) <= s.heightMetres() / 2;
    // (on this panel itself, only a panel in front of it has the laser; off it, one level with it too)
    const double reach = onOwn ? own : own + bandclear::kLevel;
    for (const auto &[j, o] : g_screens) {
        Mat op;
        double ou, ov, dist;
        if (&o == &s || !o.visible || !ScreenPose(o, &op) || !RayOnSurface(o, op, laser, &ou, &ov, &dist)) continue;
        if (std::fabs(ou) <= o.metres / 2 && std::fabs(ov) <= o.heightMetres() / 2 && dist < reach) return true;
    }
    return false;
}

}  // namespace ftvr
