// ft-screens' OpenVR side, shared by its parts: vr.cpp (the panels, their input, the C API in
// vr.h), vrgsapps.cpp (the gamescope apps' panels) and vrtiles.cpp (the dashboard tiles). The
// panel (Screen) and what each part uses of the others'. Not an interface outside ft-screens' C++: compositor.c sees vr.h only.
#pragma once

#include "vr.h"
#include "barhit.h"
#include "barside.h"
#include "battery.h"
#include "dashanchor.h"
#include "dashtiles.h"
#include "fillround.h"
#include "gsforward.h"
#include "handbacking.h"
#include "handinput.h"
#include "hidekeep.h"
#include "hoverhaptics.h"
#include "laserseen.h"
#include "levelpin.h"
#include "posemath.h"
#include "recentre.h"
#include "resizecorner.h"
#include "sysstats.h"
#include "vrcmd.h"

#include <openvr.h>

#include <array>
#include <chrono>
#include <climits>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace palmmenu {
class PalmMenu;
}
namespace universefix {   // (universefix.h)
struct Switch;
enum class Kind;
}

namespace ftvr {

using Mat = vr::HmdMatrix34_t;
using Clock = std::chrono::steady_clock;

// The pose math (posemath.h, with its test).
inline Mat Identity() { return posemath::Identity<Mat>(); }
using posemath::Column;
using posemath::Dot3;
using posemath::FaceAbout;
using posemath::FacingPose;
using posemath::FacingTurn;
using posemath::Inverse;
using posemath::Mul;
inline Mat Translation(double x, double y, double z) { return posemath::Translation<Mat>(x, y, z); }
inline Mat PanelPose(double x, double y, double z, double yawDeg, double pitchDeg, double rollDeg) {
    return posemath::PanelPose<Mat>(x, y, z, yawDeg, pitchDeg, rollDeg);
}

enum class Drag { None, Move, Resize, Roll };
enum class Mode { Always, Dashboard, Gesture, Toggle };
enum class Lasers { Always, OutsideGames, Dashboard };
enum class InGames { Visible, Hide };

constexpr double kWristZone = 0.06;  // the laser passing this close to a controller is on its wrist
constexpr double kWristLeave = 0.09; // ...and has left it beyond this (so it doesn't flicker)
constexpr double kDotRange = 0.35;   // the guide dot shows while the laser is this close
constexpr double kMinWidth = 0.15;
constexpr double kFade = 10;         // degrees over which a pinned screen fades out
constexpr double kRollSnap = 2.5;    // degrees from level where rolling snaps level
constexpr double kRollTap = 3;       // degrees: Rotate pressed and turned less than this is a click (levels it),
constexpr double kRollTapM = 0.015;  // ...or less than this far round (metres, at its lever: RollLever)
constexpr float kChromeIdle = 0.55f; // the controls' opacity without a laser on them
constexpr long kControlsLinger = 35; // ticks (~0.4 s) the controls stay after a laser leaves
constexpr long kAimLinger = 25;      // ticks (~0.3 s) a panel keeps the laser on after the aim leaves it

constexpr vr::TrackedDeviceIndex_t kNone = vr::k_unTrackedDeviceIndexInvalid;
// A screen pinned to the SteamVR dashboard rides on this in place of a device (UpdateDashAnchor, PinFrame): no
// device has it, so DevicePose fails for it (vr.cpp's kHandHolder are +1 and +2).
constexpr vr::TrackedDeviceIndex_t kDashboard = vr::k_unMaxTrackedDeviceCount + 3;

// A popup or dialog of a floating window: a small panel over it, cut from the same buffer.
struct Sub {
    vr::VROverlayHandle_t overlay = vr::k_ulOverlayHandleInvalid;
    int x = 0, y = 0, w = 0, h = 0;  // in the output's buffer, pixels
};

// A panel's controls (Screen::Controls): its grab bar and its resize corner. Everything else is a
// row of the bar's menu (panelmenu.h, vrbarmenu.cpp): a tap on the bar opens it (Option C, 2026-11-18).
// Hand input knows both, by their index there (handinput::Control).
constexpr int kBarPart = 0, kResizePart = 1, kControls = 2;
constexpr uint64_t kResizeQuiet = ~uint64_t(0);   // Screen::resizePaintedVersion of a handle that's put away
constexpr std::pair<int, handinput::Control> kHandControls[] = {{kBarPart, handinput::Control::Bar},
                                                                {kResizePart, handinput::Control::Tab}};

struct Screen {
    vr::VROverlayHandle_t overlay = vr::k_ulOverlayHandleInvalid, bar = vr::k_ulOverlayHandleInvalid,
                          handle = vr::k_ulOverlayHandleInvalid;   // (bar and handle: a pooled set's, while lent)
    int width = 0, height = 0;    // current buffer size (mouse scale)
    double metres = 1;
    double curve = 0;             // cylinder radius in metres; 0 = flat
    double curveSet = 0;          // the radius it's curved at, set by hand (`curveset`); 0 = automatic, its distance
    bool sizeLocked = false;      // nothing resizes it by hand: no resize handle, corner or edge (vrsizelock.cpp)
    bool resolutionLocked = false; // edges, corners and two hands scale it at the same pixels and aspect
    bool handScaled = false;      // two hands scaled it with Resolution Lock on in this drag (EndDrag sends its density)
    double tileCurve = 0;         // its own curve while it's tiled flat (tiling::FlatWhileTiled)
    const void *shown = nullptr;  // a frame arrived
    bool visible = false;         // shown in VR right now
    bool gameFloat = false;       // Float in World: it stays shown inside a game (vrgamefloat.cpp)
    int shortcuts = -1;           // Keyboard Shortcuts: what it shows gets them (1), Frametop does (0), -1 no such choice (vrshortcuts.cpp)
    std::string shortcutsName;    // ...and what that is (an app, a computer), as last answered
    bool onlyFloats = false;      // ...and that alone shows it now (UpdateVisibility)
    bool alone = false;           // hidden on its own (conceal <screen>), whatever the mode
    float alpha = 1;
    vr::TrackedDeviceIndex_t pinned = kNone;  // riding on this controller
    Mat pinRel = Identity();                  // controller -> screen (a level pin: level frame -> screen)
    levelpin::Mode pinMode = levelpin::Rigid; // on the head, Level or Walk (SCREEN_PIN_LEVEL): FloorFrame, not the headset
    Mat levelAt{};                            // a floor pin: the frame it was last placed with (MoveFramePins)
    // Pinned to the dashboard before it was seen this run (WaitForDash): in the room (pinned is kNone) until the
    // dashboard first opens (AttachDashWaits), then on it at dashRel, or (no dashRel) where it is then.
    bool dashWait = false;
    bool dashHasRel = false;                  // dashRel came with the pin (a profile's); moved meanwhile: dropped
    Mat dashRel = Identity();                 // dashboard -> screen
    Mat pose = Identity();                    // where it is in the room, when not pinned
    Drag drag = Drag::None;
    vr::TrackedDeviceIndex_t dragDevice = kNone;
    Mat dragRel = Identity();                 // device -> screen, while moving
    double grabX = 0, grabY = 0;              // resize: the grab point relative to the corner
    bool dragFacing = false;                  // move: kept facing the head (a hand ray carries it: HandRay)
    Mat dragTurn = Identity();                // ...turned from facing the head by this (a two-hand turn, vrturn.cpp)
    bool turning = false;                     // a two-hand turn is on (vrturn.cpp): it places the panel, not the carry
    Mat turnFrom = Identity();                // ...the panel's pose when it began
    // The resize handle (Controls()[kResizePart], "<prefix>.resize"): one overlay, at the corner a laser, the gaze
    // or a hand aims at (UpdateCorner; the bottom right otherwise), brighter the closer the aim, lit
    // while resizing. Any corner resizes, the opposite one staying put.
    int cornerX = 1, cornerY = -1;            // +1 right, top; one of them 0: that edge (the glow style's)
    double resizeAlong = 0;                   // an edge's: where along it the laser is (m from the middle), for its glow
    float cornerGlow = 0;                     // the aim's closeness, 0..1
    bool cornerLit = false;                   // its texture lit (resizing)
    long cornerUntil = 0;                     // aimed at until this tick (then back to the bottom right)
    int keepX = -1, keepY = 1;                // a floating window's corner that stays put as it changes size
    long keepUntil = 0;                       // ...after a resize from another corner ends, until this tick (late answers)
    bool resizeFacing = false;                // a floating window's resize: its turn from facing the head when
    Mat resizeTurn = Identity();              // grabbed, which it turns back to when let go (FaceAfterResize)
    Mat rollFrom = Identity();                // roll: the pose at the press (pinRel when pinned)
    double rollAngle = 0;                     // roll: the laser's angle around the centre then
    double rollRadius = 0;                    // roll: the lever's length then (m)
    posemath::Lever rollLever;                // roll: the knob held at its top or bottom middle, wherever on the menu it's held (RollLever)
    double rollTurned = 0;                    // roll: the most the laser has gone round since (rad; RollClick)
    bool hover[kControls] = {};               // a laser is on the bar, the resize corner
    // A press on the bar waiting to become a move or a tap (panelmenu::CarryNow, IsTap; BarHold).
    int64_t barPressMs = -1;
    vr::TrackedDeviceIndex_t barPressDevice = kNone;
    Mat barPressFrom{};                       // the device's laser then
    double barPressAlong = 0;                 // where along the bar (m from its middle): a tap's menu opens there
    bool barCarry = false;                    // the move under way began on the bar or its menu's Move All Windows (the catcher takes its release)
    unsigned handHover = 0;                   // ...a hand's pinch point is near them (bit k: control k)
    bool lasers = true;                       // MakeOverlaysInteractiveIfVisible is set
    float controls = 0;                       // the controls' fade, 0 (hidden) .. 1
    bool controlsUp = false;                  // the controls' overlays are shown
    long nearUntil = 0;                       // a laser was near the controls until this tick
    bool handNear = false;                    // a hand is at it (its buttons grow: ChromeSize)
    long handNearUntil = 0;
    long aimUntil = 0;                        // a hand controller pointed at it until this tick (UpdateAim)
    vr::TrackedDeviceIndex_t pinTarget = kNone;  // moving: rides on this controller when let go
    vr::TrackedDeviceIndex_t onWrist = kNone;    // moving: the laser is in this controller's ring
    bool barLit = false;
    uint64_t barPaintedVersion = 0;
    bool barPaintedLit = false;
    barhit::Raster barPaintedRaster{};
    hoverhaptics::Gate barBuzz;
    uint64_t resizePaintedVersion = 0;        // (kResizeQuiet: its handle's put away, QuietResizeHandle)
    int resizePaintedX = 0, resizePaintedY = 0;
    double resizePaintedArm = 0, resizePaintedOut = 0, resizePaintedIn = 0, resizePaintedAlong = 0;   // (the glow style's hit area: PaintResizeMask)
    int64_t resizeAnnouncedMs = 0;
    overlayregion::Region resizeRegion;
    std::string resizeRegionMessage;
    resizecorner::HoverBuzz resizeBuzz;
    bandclear::Depths bandRoom;               // the room the panels near it leave its resize band (UpdateBandRoom)
    std::vector<bandclear::Other> bandOthers; // ...and where those panels are on its surface (the bar's hit area: UpdateBarClear)
    double resizePaintedLimX = 0, resizePaintedLimY = 0;   // (the sharp style's target, cut to that room: PaintResizeMask)
    overlayregion::Region barRegion;          // the bar's hit area, less what lies over another panel (empty: all of it)
    std::string barRegionMessage, barMaskPainted;   // ...as the pointer helper has it, and as the bar's mask has it
    double barMaskAlong = 0, barMaskAcross = 0;     // ...and the mouse units that mask was painted in
    int64_t barAnnouncedMs = 0;
    const void *key = nullptr;    // the client buffer on it now, and its dmabuf (for cutouts)
    ft_dmabuf buf{};
    vr::SharedTextureHandle_t plain = 0;  // that buffer's SteamVR import
    uint64_t frames = 0;          // client frames presented (a cutout buffer's "serial")
    bool cutting = false;         // showing a cutout buffer (side by side) instead
    // Cutting goes on till then (ms) after the last hand or glow on it, with nothing cut out: the
    // switch between the two changes two overlay flags and the texture, which SteamVR doesn't take
    // in one frame, so each switch flashed the panel for a frame or two (2026-12-08). A hand
    // coming and going (tracking's dropouts, a hand along an edge) now switches it once.
    int64_t cutUntil = 0;
    // A floating window's cutout buffer is its crop only (vr.cpp CutBounds): SteamVR's mouse
    // positions are then in the crop, mouseX0, mouseY0 its corner in the buffer, mouseH its height.
    int mouseX0 = 0, mouseY0 = 0, mouseH = 0;
    vr::SharedTextureHandle_t cutShown = 0;  // ...this one
    double chrome = 0.3;          // the bar's width; the other controls follow it (ChromeSize)
    barside::Side barSide = barside::Side::Bottom;   // the edge its bar and buttons are on (vrbarside.cpp)
    barside::Inset barInset = barside::Inset::Default;   // ...inside that edge or past it; Default: as GRAB_BAR_INSIDE says
    double grip = 0.04;           // the corner tab's and the round buttons' size
    // A floating window's panel (see the top): the window's rectangle in the buffer, its
    // title bar's height there, and the density.
    bool floating = false;        // a spare output's panel
    int slot = 0;                 // ...its number, from 1 (its overlays exist only while a window floats)
    bool remote = false;          // a remote display: another machine's monitor, streamed (remote.c)
    bool gsapp = false;           // a gamescope app's window (the gamescope apps): gamescope draws it
    uint32_t gsWin = 0;           // ...which X window
    bool gsSeen = false;          // ...shown before (mapped again after an unmap: not anchored again)
    bool theater = false;         // ...a Steam game's: a View in Theater button where a floating window has "back to the desktop"
    bool steamDash = false;       // ...Steam's own dashboard window (vrsteamwin.cpp; its input there, its size fixed)
    // Glued flush left of this panel (Steam's menu to its page, steamglue.h): moved, shown and tiled
    // with it, no controls of its own, cropX..cropH the part of its window it shows. -1: not glued.
    int glueTo = -1;
    int gsX = 0, gsY = 0;         // ...where it is on the X screen (its popups go by it, PlaceSubs)
    std::string label;            // its name (MakePanel's: "Screen 1", "host: display", "Floating window 2")
    bool floatOn = false;         // ft-floatd has a window on it ("float" .. "unfloat")
    bool outputOn = false;        // KWin has the spare output turned on
    bool minimized = false;
    int cropX = 0, cropY = 0, cropW = 0, cropH = 0;
    int titleH = 0;
    double mpp = 0;               // metres per buffer pixel
    bool titleCarry = false;      // carried by its title bar: KWin's pointer stays at carryX, carryY
    double carryX = 0, carryY = 0;
    // A floating window carried onto a screen (UpdateDockAims): it docks there when let go, held at
    // dockGX, dockGY (its pixels) put at dockX, dockY (the screen's); -1: nowhere.
    int dockOn = -1;
    int dockX = 0, dockY = 0, dockGX = 0, dockGY = 0;
    // ...a PC window panel carried onto one of its PC's displays: it lands at dockU, dockV of the display
    // (0 to 1 across and down), held at dockFX, dockFY of the window.
    double dockU = 0.5, dockV = 0.5, dockFX = 0.5, dockFY = 0.5;
    int64_t pushedMs = -1;        // the wheel last pushed it away (ms): pushed into a screen, it lands at once (DockPushed)
    // Carried by "carry toggle" (CarryToggle, UpdateToggleCarry): the 3D mouse's ray holds carryGrab (a
    // point on it, panel-local) carryDist from the eye, facing the head, turned by carryTurn. carryMode 1
    // (Ctrl held): it moves in carryPlane's plane; 2 (Alt held): it turns about its centre, at carryAt.
    bool toggleCarry = false;
    bool layoutHeld = false;      // Move All Windows is held from its menu: every panel goes with it (vrlayoutgrab.cpp)
    int carryMode = 0;
    double carryDist = 0, carryAt[3] = {};
    double carryEye[3] = {};      // the sphere's centre (no modifier): the eyes when the carry or this mode began
    int carryAims = 0;            // "aimat"s sent while it waits for the cursor (carryWaitUntil)
    Mat carryGrab{}, carryTurn{}, carryPlane{};
    int64_t carryWaitUntil = 0;   // Tab brought it: it waits (till then) for the cursor to come to its centre
    // A resize by a corner or two fists only stretches the panel, to this many pixels at its density,
    // and the window gets them in one resize when it ends (user, 2026-10-27: "it doesn't actually update
    // the pixels ... until I release so we can have the animation be smooth"). Kept until the answer's
    // "float", or until the tick stretchUntil if none comes (kStretchAnswerTicks). 0: the crop's own size.
    // A PC window's panel the same, its stream's size for the crop (ResizeWindowPanel).
    int stretchW = 0, stretchH = 0;
    long stretchUntil = 0;
    // "hold" from ft-floatd, while KWin changes the window (its scale, its size): until holdUntilMs the
    // panel keeps its picture and crop (the compositor keeps new buffers back, ft_vr_screen_held), and a
    // "float" waits in held* to go up with the next buffer. holdCapMs: the latest it can last.
    int64_t holdUntilMs = 0, holdCapMs = 0;
    bool heldFloat = false;
    double heldMpp = 0;
    int heldX = 0, heldY = 0, heldW = 0, heldH = 0, heldTitle = 0;
    std::map<int, Sub> subs;
    uint64_t universe = 0;        // the SteamVR universe it was placed in (0: not known yet; universefix.h)
    recentre::Stood from;         // where your head was when it was last placed or moved, in that universe
    // Attention (UpdateAttention): what ft_vr_screen_attention answers, and until when (ms)
    // it stays focused or in view after the last reason for it.
    ft_attention attention = FT_FOCUSED;
    int64_t inputMs = INT64_MIN / 2;  // the last pointer event on it or its controls
    int64_t useMs = INT64_MIN / 2;    // the last click, scroll or drag on it (not a pointer passing over: the front slot's keep)
    laserseen::Seen laserOn;          // ...from a laser, by whose (a controller's or a hand ray's, not the 3D mouse's; NoteLaser)
    // How far out and how big it was before a hand or "grab that" took it (RememberPlace): a throw,
    // flick or push sends it out that far, at that size (SendBack). Forgotten once it's put down out
    // past kPlacedFar (that's its distance now).
    bool hasBefore = false;
    double beforeDist = 0, beforeWidth = 0, beforeCurve = 0;
    int64_t handPointerMs = INT64_MIN / 2;  // a hand last moved the pointer on it (kHandPointerMs)
    int64_t focusUntil = 0, viewUntil = 0;
    double heightMetres() const {
        if (stretchW > 0) return metres * stretchH / stretchW;   // (a floating window or a PC window's panel)
        if ((floating || glueTo >= 0) && cropW > 0) return metres * cropH / cropW;
        return width > 0 ? metres * height / width : metres * 9 / 16;
    }
    // Buffer pixels from OpenVR's mouse position on the panel (its origin is bottom left).
    // A cropped panel too: SteamVR gives the position in the whole texture, not the crop.
    // whole: a floating window's popup, a crop of the whole buffer even while the panel shows a
    // cutout buffer (CropOverlay), so not in the cutout's terms (mouseX0, mouseY0, mouseH).
    void ToBuffer(double mx, double my, double *x, double *y, bool whole = false) const {
        if (whole) *x = mx, *y = height - my;
        else *x = mouseX0 + mx, *y = mouseY0 + (mouseH > 0 ? mouseH : height) - my;
    }
    std::array<vr::VROverlayHandle_t, kControls> Controls() const { return {bar, handle}; }
    std::array<vr::VROverlayHandle_t, kControls + 1> All() const { return {overlay, bar, handle}; }
    // One of KWin's outputs: a desktop screen (not a floating window's, a remote display or an app's).
    bool Desktop() const { return !floating && !remote && !gsapp; }
};
extern std::map<int, Screen> g_screens;

// A button pressed on a screen belongs to KWin until it comes up, wherever the laser is by
// then: a window move or a drag and drop can end between panels. SteamVR sends the release
// only to an overlay under the laser, so while the pressing laser is on none of our panels,
// an invisible catcher sits on it, at the distance where it last met one, and a release
// there goes to KWin at the pointer's last spot. While a button is held, the laser leaving
// a screen doesn't take KWin's pointer away either, as with a real mouse; crossing onto
// another screen still moves it there.
struct Press {
    uint32_t buttons = 0;                     // held, as bits (1 << (BTN_* - BTN_LEFT))
    vr::TrackedDeviceIndex_t device = kNone;  // the laser that pressed them
    int screen = -1;                          // where KWin's pointer is: the last screen the laser was on
    int origin = -1;                          // the screen the first button went down on
    int remoteOn = -1;                        // pressed on a remote screen: the remote screen nearest along its laser
    double x = 0, y = 0;                      // ...and where on it, in buffer pixels
    double distance = 1;                      // from the laser's start to the last panel it met
    long upAt = -1;                           // the pointer helper saw left come up: release it at this tick
    int64_t idleSince = -1;                   // the pressing controller has held nothing since (ms, ReleaseStuck)
    bool torn = false;                        // KWin has had the release: a window torn off its screen (TearOff)
    uint64_t serial = 0;                      // counts presses (a first button down): which press this is
};
extern Press g_press;

// ---------------------------------------------------------------- vr.cpp's, for the other parts

extern bool g_vr;
extern bool g_ctrl, g_alt, g_meta, g_shift;   // held on a keyboard (ft_vr_key)
extern bool g_manual;   // the hide key's switch
extern hidekeep::Keep g_hideKeep;   // ...and what of it lasts through a game
extern bool g_paused;   // Frametop paused for a VR game: everything hidden but the panels that float in it (gamefloat.h)
extern bool g_quickOnly;   // Quick Access alone, the desktop closed (--quick-only)
extern bool g_gameRunning;   // a VR game Frametop gives way to
extern InGames g_inGames;    // whether the panels hide in one
int64_t NowMs();
bool DevicePose(vr::TrackedDeviceIndex_t dev, Mat *out);
bool LaserPose(vr::TrackedDeviceIndex_t dev, Mat *out);   // where its laser starts, pointing down its -z
const char *HandName(vr::TrackedDeviceIndex_t i);   // "left", "right", "head", "dashboard" or "none"
bool IsHandController(vr::TrackedDeviceIndex_t i);   // a hand's controller (not the 3D mouse's, not a hand)
int ControllerHolds(vr::TrackedDeviceIndex_t dev);   // a button down on it: 1, 0, or -1 (SteamVR won't say)
vr::EVROverlayError PinShow(vr::VROverlayHandle_t overlay);
void SendRelay(const std::string &msg);
void RunLayout(const std::vector<std::string> &args);   // `ft-layout ARGS` in the background
bool GazeModeOn();   // the pointer helper says gaze mode is on (vrgazemode.cpp; asks every 2 s, call it each tick)
void AnnounceOverlay(const char *key);
void SendDashpatch(const std::string &msg);   // to ft-dashpatch (@ft_dashpatch)
bool MakePanel(Screen &s, const char *prefix, const char *label);
void SetAbsolute(Screen &s, const Mat &pose, uint64_t universe = 0);
void ApplyCurve(const Screen &s);
void CapCurve(Screen &s);
void FitCurve(Screen &s);
void SettleCurve(Screen &s);   // on its way somewhere, its curve half bent: the one it was going to, before it's read or set
double CurveCap(const Screen &s);                    // how far round a curved panel may bend, radians (SCREEN_CURVE_MAX_DEG)
void SetCurveRadius(Screen &s, double radius);        // a radius set by hand, 0 = automatic (`curveset`)
double CurveFor(const Screen &s, double automatic);   // the radius a curve of `automatic` gets: the one set by hand, if any
void KeepCorner(Screen &s, double oldW, double oldH);
void PlaceChrome(Screen &s);
void ApplyAlpha(const Screen &s);   // its overlays' alpha now (the bar lit while hovered, held or its menu's open)
void PlaceSubs(const Screen &s);
void EndDrag(Screen &s);
void EndDragsBy(vr::TrackedDeviceIndex_t dev);
void EndBarCarriesBy(vr::TrackedDeviceIndex_t dev);   // only bar carries: a carry_toggle carry stays
void UpdateVisibility();
bool VrGameOn();    // a VR game runs, or its pause goes on just after it (gamefloat.h)
void CheckGame();   // whether a VR game runs, asked now (UpdateGame asks twice a second)
Mode EffectiveMode();
int ScreenIndexOf(const Screen &s);
Screen *Find(int one_based);
bool ScreenPose(const Screen &s, Mat *out);
void PinIn(Screen &s, vr::TrackedDeviceIndex_t dev, const Mat &rel, levelpin::Mode mode);
vr::EVROverlayError PinHide(vr::VROverlayHandle_t overlay);
void SetWidth(Screen &s, double metres);
int PictureW(const Screen &s);
int PictureH(const Screen &s);
bool FreeResizeRemote(const Screen &s);  // PC window or app that reflows on resize
bool IsWindowPanel(const Screen &s);   // a PC app window's panel (DEE-345)
void Stretch(Screen &s, int w, int h);
void SendStretch(Screen &s);
bool FarStretching(const Screen &s);   // two hands pull its corners
const dashanchor::Anchor &Dash();   // Steam's bar's frame, read each tick (dashboard pins ride on it)
Mat DashFrame();
bool GuessDash(const Mat &head);   // before the bar's first read: its frame guessed from the head (the tiles ride on it)
Mat OnSurface(const Screen &s, double u, double v, double dz);   // a point on its surface (along the arc when curved)
double DashWidth();   // the bar's width in the room, metres (0: not known)
double DashHeight();   // ...its height
uint32_t ButtonBit(uint32_t linuxButton);
uint32_t LinuxButton(uint32_t vrButton);
bool FromLaser(const vr::VREvent_t &ev);
void NoteLaser(Screen &s, const vr::VREvent_t &ev);   // a laser's event on it: whose, and when (Screen::laserOn)
int OurPointer(uint32_t d);
bool ModCarry(Screen &s, int index, vr::TrackedDeviceIndex_t dev, uint32_t button, double x, double y);
bool CarryScroll(const vr::VREvent_t &ev);
bool CarryClick(const vr::VREvent_t &ev);
void ReleaseAwayBy(vr::TrackedDeviceIndex_t dev, uint32_t vrButton, void (*handle)(const struct ft_event *, void *), void *data);
double Apart(const Mat &a, const Mat &b);
double BarIn(const Screen &s);    // the bar row's line, metres in from the panel's edge (negative: past it)
bool BarInside(const Screen &s);  // its bar inside its edge: its own choice, else the setting's
barside::UV BarSpot(const Screen &s, double along);   // a spot on the bar's line, `along` from its middle
void DoReset(int panel, const char *how);   // the layout reset (ft-layout reset), confirmed `how` (from panel's menu; -1 none)
bool ModeVisible();    // the screens show now (the mode, the manual toggle, not paused)
bool LasersByMode();   // controllers' lasers work our panels now (SCREEN_LASERS, not in a game or Gamepad mode)
extern double g_barPaddingX, g_barPaddingY;   // the grab bar's hit padding (GRAB_BAR_PADDING_X/Y, cm)
extern bool g_barInside;                      // bars inside their panels' edges (GRAB_BAR_INSIDE), a panel's own choice aside

// ---------------------------------------------------------------- vrtiles.cpp's

// The DASH_TILE_* numbers in frametop.conf (read at start, and live from Frametop Settings'
// "handsetting"), with their ranges.
struct TileSetting {
    const char *name;
    double *value;
    double lo, hi;
};
std::array<TileSetting, 9> TileSettings();
bool SetTileSetting(const char *name, double value);   // false: not one, or out of its range
extern dashtiles::Memory g_tileMemory;   // each app's or display's last state (its key's)
void LoadTileMemory();
void SaveTileMemoryDue();   // on the tick: written once it's 2 s after a change
void FlushTileMemory();     // stopping: a change not written yet, written now
bool TileAnchored(int i);
bool TileTiled(int i);
void SetTileStayDefault(bool on);   // DASH_TILE_STAY: anchored panels stay shown with the dashboard closed (unless set per panel)
void SetNewWindowsTiled(bool on);   // NEW_WINDOWS_TILED: a new window comes on the tiles (0: in the room), unless its app has a place
void SetTileFollow(bool on);        // DASH_TILE_FOLLOW=1: an opening far from the tiles brings them round you
void SetTileStayTheater(bool on);   // DASH_TILE_STAY_THEATER: ...over a game in SteamVR's theater too
void SetTileLookFocus(bool on);   // DASH_TILE_LOOK: the tiling keys act on the panel you look at when no pointer is on one
bool TileStays(const Screen &s, int i);   // shown with the dashboard closed
void SetTileAtBar(bool on);   // DASH_TILE_AT_BAR: the wall at Steam's bar (tileframe.h's AtBar), else as set
void RetileDash();
bool TileGroup(Mat *out);             // the tiles' group frame in the room (false: the dashboard has no place yet)
void TileGroupTo(const Mat &world);   // ...there now, and everything on the dashboard with it
// Moved there by hand (Move All Windows) and let go, the head at `head` (null: no telling, so it comes round you): it stays (tilekeep.h).
void TileGroupPut(const Mat *head);
void TileAnchor(int i, dashtiles::Stay stay, const char *by, int leftOf = -1);   // (leftOf tiled: a column just left of its)
void TileUnanchor(int i, const char *by);
void TileInRoom(int i, const char *by);   // Placement's In the Room: off the tiles, its app (a window's) kept in the room
void TileKnown(int i, const std::string &key, bool floated = false);   // floated: floatapp's "asked" (tilestate.h)
void TileGone(int i);
// Frametop is stopping: a panel going from now on leaves no gap to fill (TileGone).
void TilesStopping();
bool TileShown(const Screen &s, int i, bool dashUp);
void TileDrop(Screen &s, int i);
void TileResized(Screen &s, int i);
// Between these, TileResized only records each tile's new size; the last ReleaseTiles retiles once.
// (Two tiles let go together, as a both-resize: each read its size from the grid before either moved it.)
void HoldTiles();
void ReleaseTiles();
void UpdateDashTiles();
void PlaceTileBorder();
void TileGlowTarget(int *on, bool *hot);   // the panel the centre's glow is round now, and whether it's a drop onto it (vrtilecentre.cpp)
bool TileCurveToggle(const Screen &s);     // a tile's curve on or off (false: not one)
bool TileCurveRadius(Screen &s);           // its radius set by hand, or automatic again: laid out again (false: not a tile)
bool TileIsCentre(int i);                  // the tiles' centre display now
bool TileTakeCentre(int i, const char *by);   // the centre display now, the one before in its place (false: nothing to do)
// ---------------------------------------------------------------- vrtilecentre.cpp's
void PlaceCentreGlow();   // the centre display's blue glow, behind it or a tile dragged onto it
void TileStay(int i, bool on, const char *by);   // anchored: shown with the dashboard closed too, or not
void TileCommand(vrcmd::Verb verb, vrcmd::Cmd &parsed, const char *cmd, char *reply, int size);

// ---------------------------------------------------------------- vrquick.cpp's

// Quick Access over the palm (quickaccess.h): each tick, after the palm menu's Update.
struct QuickAccessIn {
    const palmmenu::PalmMenu *palm = nullptr;
    const std::vector<handcut::Hand> *shown = nullptr, *seen = nullptr;   // the hands drawn (predicted), and as seen
    Mat head{};
    bool haveHead = false;
    bool busy[2] = {false, false};   // that hand holds or presses something (near input, "grab that")
};
void UpdateQuickAccess(const QuickAccessIn &in);
bool QuickAccessEngaged(int side);   // that palm's card has the other hand's fingertip or a laser on it
bool QuickAccessHasHand(int side);   // that hand's fingertip is at the other palm's card: the card's, not near input's
// The palm menu's Steam menu (vr.cpp: ft-steam's menu, which closes the dashboard if it's open), for
// that hand's pinch: UpdateQuickAccess does a released pinch, the tile its drag lit.
void PalmSteamMenu(int side);
void PollQuickAccess(void (*handle)(const struct ft_event *, void *), void *data);
void DestroyQuickAccess();

// ---------------------------------------------------------------- vrstats.cpp's

// The palm card's readouts (sysstats.h), read again when a second has passed; ForgetStats when it hides,
// so the next show's CPU is over a fresh second.
const sysstats::Words &SystemStats(int64_t nowMs);
// ...and its battery line (battery.h), read every other second.
const battery::Reading &BatteryNow(int64_t nowMs);
void ForgetStats();

// ---------------------------------------------------------------- vrresetask.cpp's

void ShowResetAsk(int panel);   // "Reset the layout?": a click or a tap on it resets (DoReset)
void HideResetAsk();
void UpdateResetAsk();   // each tick: it follows its panel; a fingertip through it is the tap
void PollResetAsk(void (*handle)(const struct ft_event *, void *), void *data);

// ---------------------------------------------------------------- vrbarside.cpp's

// Each panel's bar edge (barside.h), remembered by its key (TileKnown's) in ~/.config/frametop-bars.txt.
void LoadBarSides();
void BarSideKnown(int i, const std::string &key);   // its key now: its remembered edge, if any
void BarSideGone(int i);
bool SetBarSide(int i, barside::Side side, const char *by);   // false: no such panel
bool SetBarInset(int i, barside::Inset inset, const char *by);   // inside its edge, past it, or as the setting says

// ---------------------------------------------------------------- vrgamefloat.cpp's

// Float in World (gamefloat.h), remembered by each panel's key (TileKnown's) in ~/.config/frametop-gamefloat.txt.
void LoadGameFloats();
bool GameFloatOffered(const Screen &s);   // false: it stops for a game (a remote display, Steam's window)
void GameFloatKnown(int i, const std::string &key);   // its key now: on, if it's remembered so
void GameFloatGone(int i);
bool SetGameFloat(int i, bool on, const char *by);   // false: no such panel, or it isn't offered there

// ---------------------------------------------------------------- vrshortcuts.cpp's

// Whether what a panel shows gets the keyboard shortcuts: asked ("ask"), or switched ("on", "off"); the
// answer comes as the command "shortcuts N on|off|none [NAME]" (ShortcutsAre; false: no such panel).
void AskShortcuts(int i, const char *verb);
bool ShortcutsAre(int i, const char *state, const char *name);

// ---------------------------------------------------------------- vr.cpp's head pins

extern levelpin::Mode g_pinMode;   // SCREEN_PIN_LEVEL: how new head pins follow the head
bool HeadPinFrame(levelpin::Mode mode, Mat *out);   // what a head pin in `mode` rides on, this tick (false: no head pose)
// Pinned at `rel` from what it rides on, or where it is in the room, `p` (false: no pose for `dev`).
void PinIn(Screen &s, vr::TrackedDeviceIndex_t dev, const Mat &rel, levelpin::Mode mode);
bool PinAt(Screen &s, vr::TrackedDeviceIndex_t dev, const Mat &p);

// ---------------------------------------------------------------- vrviewpin.cpp's

// Keep in View remembered for a floating window's or a game's panel, by its key (TileKnown's), in
// ~/.config/frametop-viewpin.txt (viewpin.h).
void LoadViewPins();
bool ViewPinKept(const Screen &s);   // its pin is remembered here (false: the layout's, or Steam's own window)
bool ViewPinKnown(int i, const std::string &key, bool floated);   // its key now: true, it opens in view (nowhere else)
void ViewPinGone(int i);
void UpdateViewPins();   // each tick: what changed is remembered, and written 2 s later
void FlushViewPins();    // stopping: a change not written yet, written now

// ---------------------------------------------------------------- vrsizelock.cpp's

// Each panel's size lock, remembered by its key (TileKnown's) in ~/.config/frametop-sizelock.txt.
void LoadSizeLocks();
void ToggleResolutionLock(int i);
void SizeLockKnown(int i, const std::string &key);   // its key now: locked, if it's remembered so
void SizeLockGone(int i);
bool SetSizeLock(int i, bool on, const char *by);   // false: no such panel
void QuietResizeHandle(Screen &s);   // a locked panel's resize handle: hidden, with nothing to aim at
// vrbandroom.cpp: the room the other panels leave each panel's resize band, past each edge and corner
// (Screen::bandRoom; bandclear.h), and whether a laser is on another panel than this one, at pose p.
void UpdateBandRoom();
bool LaserOnOther(const Screen &s, const Mat &p, const Mat &laser);
// ...and the grab bar past its panel's edge gives up the part of its hit area that lies over another panel
// (bandclear.h's Uncovered): the bar's mask, ft-screens' own tests (OnBarRegion) and the pointer helper's.
void UpdateBarClear(Screen &s);
bool OnBarRegion(const Screen &s, double x, double y);   // x, y: 0..1 on the bar's canvas, y up
barside::Box BarBox(const Screen &s);   // the bar's rectangle on the panel's surface, its hit padding with it
bandclear::Depths GlowDepths(const Screen &s);   // the glow style's band past each edge and corner, as deep as it is now
bool HasGlued(int index);   // a panel is glued to this one (Steam's menu, to Steam's tile)
// vrresizeboth.cpp: a resize by `dev` just started at a's edge, where its band and the next panel's would
// lie over each other: that panel is resized along with it, by its facing edge.
void StartResizeBoth(Screen &a, vr::TrackedDeviceIndex_t dev);
void SetResizeBoth(bool on);   // RESIZE_BOTH: off, a grab between two panels resizes the one it is on

// ---------------------------------------------------------------- vrcurveradius.cpp's

// Each panel's curve radius set by hand, kept: the layout's (a desktop screen, a remote display), or
// remembered by its key (TileKnown's) in ~/.config/frametop-curveradius.txt (an app's or a game's panel).
void LoadCurveRadii();
void CurveRadiusKnown(int i, const std::string &key);   // its key now: its remembered radius, if any
void CurveRadiusGone(int i);
void KeepCurveRadius(int i);   // the radius it has now (Screen::curveSet), kept

// ---------------------------------------------------------------- vrlayoutgrab.cpp's

void LayoutGrabStart(Screen &s, int index, vr::TrackedDeviceIndex_t dev);   // Move All Windows held from panel `index`
void UpdateLayoutGrab();   // each tick: every panel it moves where the laser has them; let go, it ends
bool LayoutCarrying();     // it's on
bool LayoutMoves(int i);   // ...and moves that panel
void LayoutShifted();      // the room's panels were moved under it (ShiftRoom)
void LayoutLetGo(const char *why);   // let go where it is, if it's on (paused, a reset, the held panel placed by a command)
void LayoutPlaced(int i);  // a command places panel i

// ---------------------------------------------------------------- vr.cpp's, for the layout's carry

void ArrangeDesktopSoon();   // KWin's outputs follow where the screens are, in a moment
void SpinForget(int i);      // out of the lazy susan's turn, where it is
bool HeldElsewhere(const Screen &s, int i);
bool StepOnItsWay(Screen &s, int i, const Mat &step);
void StepPlaces(const Mat &step, const recentre::Stood *reset = nullptr);   // a reset: everything went, and you stand there

// ---------------------------------------------------------------- vr.cpp's, for vrcarry.cpp

extern handinput::HandInput g_handInput;   // near hand input (UpdateHandInput)
void SendPointer(const std::string &msg);   // to the pointer helper
// The ray device dev carries a panel by: from the eye, through the cursor (a hand ray: the laser itself).
bool CarryRay(vr::TrackedDeviceIndex_t dev, double eye[3], double dir[3]);
Mat RayMat(const double eye[3], const double dir[3]);   // that ray as a laser's pose
// Where a laser meets the screen's surface: u along it (along the arc when curved), v up, metres from
// its centre, and how far along the laser.
bool RayOnSurface(const Screen &s, const Mat &p, const Mat &laser, double *u, double *v, double *dist = nullptr);
bool RayOnPlane(const Mat &p, const Mat &d, double *x, double *y);   // where a laser meets a pose's plane: x right, y up, from it
bool LevelledPose(const Mat &p, const Mat &pivotLocal, Mat *out);   // p with its roll undone about pivotLocal
void CarrySet(Screen &s, const Mat &l);   // the carried panel put at l, the carry kept on from there
void Push(Screen &s, double notches);     // the wheel: away from the head, or nearer
void FinishDrag(Screen &s, int index);    // let go (pinned to an armed wrist, docked)
void ForgetIfPlacedFar(int i, Screen &s);

// ---------------------------------------------------------------- vr.cpp's, for the recentre

void SettleForReset();       // the front slot's panel home, what's on its way there
uint64_t UniverseNow();

// ---------------------------------------------------------------- vrrecentre.cpp's

void RecentreCommand(const vrcmd::Cmd &c, char *reply, int size);

// ---------------------------------------------------------------- vrarrangedfrom.cpp's

void ArrangedFromCommand(const vrcmd::Cmd &c, char *reply, int size);
void ArrangedFromHead(const Mat &head);    // a reset arranged the room's panels round your head now (RecentreCommand)
void ArrangedFromShifted(const Mat &by);   // the room was shifted on your floor (ShiftRoom)
void ArrangedFromFollows(const universefix::Switch &sw, universefix::Kind from);   // a universe change

// ---------------------------------------------------------------- vrbarhold.cpp's

void BarPressed(Screen &s, vr::TrackedDeviceIndex_t dev, double along);   // its bar pressed: it waits (BarHold)
void BarCarry(Screen &s, const char *why);   // its waiting press becomes a move now
void BarHold(Screen &s);   // each tick: a waiting press held or moved enough starts the move
vr::TrackedDeviceIndex_t BarHolder();   // the device of a bar's press, waiting or carrying (kNone: none)
bool BarHeldBy(vr::TrackedDeviceIndex_t dev);   // ...by this device
// The next event on one of our overlays (false: none), a bar's press seen first: a carry's wheel pushes
// the carried panel (CarryScroll), a bar press's release is the bar's (a tap, or its move's end), and
// neither comes back; a press by a laser whose bar press is still on means its release was lost. Another
// button of a laser that holds a panel goes nowhere (HoldClick).
bool PollOverlay(vr::VROverlayHandle_t overlay, vr::VREvent_t *ev);

// ---------------------------------------------------------------- vrholdturn.cpp's

// A click that isn't for what's under the laser: true, it goes no farther. A button but the left of a device
// that holds a panel by its bar or title bar (a stick's click, most likely) and its release go nowhere; the
// left's release on another overlay than the panel's, once the grip turned it off the laser, lets it go.
bool HoldClick(vr::VROverlayHandle_t overlay, const vr::VREvent_t &ev);
// Each tick, before the panels follow their holders: the grip of a controller that holds one turns it.
void UpdateHoldTurn(void (*handle)(const struct ft_event *, void *), void *data);

// ---------------------------------------------------------------- vrhandscroll.cpp's

bool FrametopHand(uint32_t d);   // one of Frametop's hand controllers (vr.cpp's)
// A panel's event, seen first: true if a hand's scroll or fling there takes it (no more of it).
bool HandScrollEvent(int index, const vr::VREvent_t &ev, void (*handle)(const struct ft_event *, void *), void *data);
void UpdateHandScroll(void (*handle)(const struct ft_event *, void *), void *data);   // each tick: it scrolls

// ---------------------------------------------------------------- vrbarmenu.cpp's

// Its menu (panelmenu.h): a tap on its bar opens the main page, a right click the edges, `along` metres
// from the bar's middle; again on the same bar, it closes.
void OpenBarMenu(int i, double along, bool edges);
void CloseBarMenu(const char *why);   // (if it's open)
bool BarMenuOn(int i);   // its menu is open (its controls stay)
// Hand input leaves the panel to its menu: while the menu's open, and after a fingertip pressed a row or
// closed it until that tip has come back out (so the same poke doesn't go on into the panel's content).
bool BarMenuHasHands(int i);
void UpdateBarMenu();    // each tick: it follows its panel; a fingertip through a row presses it
// A PC app window's scale (vrappscale.cpp): 0 for a panel that has none.
double AppScale(int i);
void SetAppScale(int i, double scale);
void ForgetAppScale(int i);   // its panel went
void UpdateAppScale();   // each tick: Meta+scroll's, once the wheel rests
int TypingPanel();       // the panel typing goes to (compositor.c's keys_update), -1 Steam (vrgamepad.cpp's)
void UpdateVoice();      // each tick: dictation's notice (vrvoice.cpp)
void UpdateNotice();     // each tick: a notice in the wearer's view (vrnotice.cpp)
void PollBarMenu(void (*handle)(const struct ft_event *, void *), void *data);

// ---------------------------------------------------------------- vrgsapps.cpp's

void GsGeometry(Screen &s, int index, const gsforward::Window &w);
void GsStep();
void GsPanelEvents(Screen &s, int index);
void GsResize(int index, int w, int h);
void GsSwitch(bool on, const char *why);   // (why: the setting, or the stream that holds it off)
void GsShutdown();
bool GsTyping();
int GsTypingPanel();   // (the app panel with the typing, -1: none)
bool GsKey(uint32_t code, int value, bool elsewhere, gsforward::Mods now);
void GsBlur();
uint32_t GsSteamApp(int index);      // the Steam app id of the game on an app panel (0: none, or not Steam's)
bool GsCanTheater(int index);         // a Steam game's panel, not lent: its grab bar menu offers View in Theater
void GsToTheater(int index);          // View in Theater: its window lent to SteamVR's theater (gstheater.h)
void GsTheaterWord(unsigned app);     // ft-dashpatch: the game SteamVR's theater shows (0: none)
unsigned GsTheaterApp();              // ...the one it last said
bool GsInTheater();                   // SteamVR's theater shows a lent game (the tiles hide then)

// ---------------------------------------------------------------- vrsteampad.cpp's

void UpdateSteamPad();            // each tick: which Steam game has the gamepads (steampad.h)
void SteamPadClicked(int index);  // a click on an app's panel
void SteamPadSteamClicked();      // a click on Steam's own window

// ---------------------------------------------------------------- vrsteamwin.cpp's

int SteamDashIndex();   // Steam's window's panel index while Steam's windows are ours, else -1
// The window pixels glued left of panel `index` at its density (Steam's menu, steamglue.h): its
// tile is that much wider. 0: none.
int GluedPx(int index);
void SteamDashStep();
void SteamDashEvents(Screen &s, int index);
void SteamDashSwitch(bool on, const char *why);
// Steam's page in SteamVR's theater or not (ft-dashpatch's "steamvrmode", its fourth number).
void SteamDashTheater(bool on);
void SteamDashToTheater();   // Steam's page into SteamVR's theater (its tile's grab bar menu)
bool SteamDashInTheater();   // SteamVR's theater shows Steam's page (the tiles hide then)
void SteamDashShutdown();

// ---------------------------------------------------------------- vrpcstream.cpp's

// gamescope's windows as panels of ours: each setting as read, held off while a PC streams through
// Steam (pcstream.h). They switch GsSwitch and SteamDashSwitch; nothing else does.
void ForwardApps(bool on);    // GSAPP_PANELS
void ForwardSteam(bool on);   // STEAM_DASH_PANEL
void PcStreamStep(bool linkIsScene);   // twice a second: a stream begun or ended (linkIsScene: Steam Link's client)
bool RemotePlays();           // Steam's Remote Play client runs
const char *PcStreamName();   // what streams, for the readout ("none")

// ---------------------------------------------------------------- vr.cpp's, for the bar's menu

void ToggleCurve(Screen &s);
void LevelScreen(Screen &s, int index, const char *by);
void StartDrag(Screen &s, Drag mode, vr::TrackedDeviceIndex_t dev);
bool HandRay(uint32_t d);   // a hand's laser: a hand controller's, or our pointer device while a hand ray drives it
void TurnWord(const char *words, char *reply, int size);   // the pointer helper's "turn ..." (vrturn.cpp)
bool RollClick(const Screen &s);   // a roll pressed and let go, not turned: a click (levels it)
void TogglePinView(Screen &s, int index, const char *by);
void PlaceInRoom(Screen &s, int index, const char *by);   // off the dashboard, the head or a wrist
void PinToDash(Screen &s, int index, const char *by);     // on the dashboard on its own, where it is (not tiled)
void PaintBar(Screen &s);   // its bar's texture: blue while armed to dock or its menu is open
void SendFloat(const std::string &msg);   // to ft-floatd
bool HandsFrame();   // hand input had a new hands frame this tick
bool IndexTipIn(int side, const Mat &frame, double out[3]);   // that hand's index fingertip in `frame`'s coordinates, if it's seen
bool PinchPointIn(int side, const Mat &frame, double out[3]);   // ...its pinch's contact, between thumb and index tips
std::string DeviceLabel(vr::TrackedDeviceIndex_t dev);

unsigned SteamVRHands();   // 1 the left, 2 the right controller in SteamVR's own gamepad mode, 4 SteamVR's laser is on (ft-dashpatch's word; 0 without it)
bool SteamVRSaysGamepad();   // SteamVR is in its own Gamepad mode (the same word)
bool SteamVRGamepad();       // ...and it holds our lasers off (padmode.h's SteamVRHolds)
bool ControllersInUse();   // a side is a controller's by the pointer helper's word, or no word: can't tell (vr.cpp's)

// ---------------------------------------------------------------- vrgamepad.cpp's

// The panel gamepad mode is on or starting for, -1 none. It stays shown where the panels show only
// with the Steam menu, which the mode closes.
int PadPanel();
bool PadHoldsLasers();   // gamepad mode is on or starting: no laser of ours on any panel
bool PadOffered();       // the pill may show over the panel typing goes to: a game's, with the controllers in use
bool PadLaserGrace();    // ...just over: our lasers are on whatever SteamVR's mode says
void UpdatePill();       // each tick: the pill over its panel
bool LaserOnPill(const Mat &laser);   // a laser is on it
void PollPill(void (*handle)(const struct ft_event *, void *), void *data);
void UpdatePad();        // each tick: the mode's ends, and its word to the input relay
bool PadLeave(const char *why);          // "padmode off": false when it wasn't on
void PadState(char *reply, int size);    // "gamepadpill"'s reply

// ---------------------------------------------------------------- vrdeskedge.cpp's

// A desktop screen held by an edge (sx or sy 0, not a corner) changes its resolution, not its scale.
bool DesktopEdge(const Screen &s, int sx, int sy);
// ...that edge to hx, hy (m from its centre, grabbed grabX, grabY off it): stretched to that many pixels.
void ResizeDesktopEdge(Screen &s, double hx, double hy, double grabX, double grabY, int sx, int sy);
void SendDesktopSize(const Screen &s);   // let go: KWin's output gets the stretch's pixels, the layout keeps them

// ---------------------------------------------------------------- vrkbspot.cpp's

// dev's laser is on Full Keyboard's panel, before `behind` (an overlay it may also be on). SteamVR's own
// laser goes through it (its keys take the pointer helper's pokes, not mouse events), so the panel behind
// still hears the device.
bool LaserOnFullKeyboard(vr::TrackedDeviceIndex_t dev, vr::VROverlayHandle_t behind);

// Full Keyboard's panel as it is now, if it's shown (a hand is drawn over it: handbacking.h).
bool FullKeyboardPanel(handbacking::Surface *out);

}  // namespace ftvr

extern "C" int g_mouseScreen;                       // (vr.cpp's: the panel under the 3D mouse)
extern "C" vr::TrackedDeviceIndex_t g_mouseDevice;  // ...and its device
