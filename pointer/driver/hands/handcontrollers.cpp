// pointer/driver/hands/handcontrollers.h
#include "handcontrollers.h"

#include "../../../conf/ft_conf.h"
#include "../../../conf/vrdevices.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <sstream>
#include <ctime>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>

using namespace vr;

namespace fthand {

namespace {

double Monotonic() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return double(ts.tv_sec) + double(ts.tv_nsec) * 1e-9;
}

Pose PoseOf(const HmdMatrix34_t &m) {
    md::Basis b{{m.m[0][0], m.m[1][0], m.m[2][0]}, {m.m[0][1], m.m[1][1], m.m[2][1]}, {m.m[0][2], m.m[1][2], m.m[2][2]}};
    return {{m.m[0][3], m.m[1][3], m.m[2][3]}, FromBasis(b)};
}

std::string MapPath() {
    const char *home = std::getenv("HOME");
    return std::string(home ? home : "") + "/.config/frametop/hand-buttons.conf";
}

std::string GamePosesPath() {
    const char *home = std::getenv("HOME");
    return std::string(home ? home : "") + "/.config/frametop/hand-game-poses.conf";
}

constexpr double kHandStale = 0.3;     // no frame with the hand for this long: the hand is lost (s)
constexpr double kMinFlipS = 2.0;      // a side connects or goes at most once in this long (s)
constexpr int kFlipsWarn = 100;        // role changes before the log warns (SteamVR gives up near 185)
constexpr int kFlipsStop = 150;        // ... and after which the hand controllers stay as they are
constexpr double kGuideStale = 15 * 60;  // the pose guide's flag older than this is left over (poseguide.h's kStale, s)

// A file's change time in ns, so two writes in one second still differ.
int64_t MtimeNs(const struct stat &st) { return int64_t(st.st_mtim.tv_sec) * 1000000000 + st.st_mtim.tv_nsec; }

// The first line of a file the pointer helper keeps in $XDG_RUNTIME_DIR/frametop-hands, and how long ago it
// wrote it (s; negative: there is none).
double HelperFile(const char *name, std::string *text) {
    const std::string path = fh::RuntimeDir() + "/" + name;
    struct stat st;
    if (stat(path.c_str(), &st) != 0) return -1;
    timespec wall;
    clock_gettime(CLOCK_REALTIME, &wall);
    std::ifstream f(path);
    std::getline(f, *text);
    return double(wall.tv_sec - st.st_mtim.tv_sec) + double(wall.tv_nsec - st.st_mtim.tv_nsec) * 1e-9;
}

}  // namespace

void HandControllers::Add() {
    for (Side &s : side_)
        VRServerDriverHost()->TrackedDeviceAdded(s.device.Serial(), TrackedDeviceClass_Controller, &s.device);
}

void HandControllers::RunFrame() {
    const double now = Monotonic();
    CheckGate(now);
    CheckMap(now);
    CheckConf(now);
    CheckGamePose(now);
    CheckTyping(now);
    CheckTaken(now);
    ReadHands(now);
    CheckOtherControllers(now);
    tracking_ = tracker_.Running(now);
    if (tracker_.changed())
        VRDriverLog()->Log(tracking_ ? "ft_pointer: hand tracking runs: the hands can be controllers"
                                     : "ft_pointer: no hand tracking for a minute: the hand controllers stay, out of range");
    for (Side &s : side_) {
        if (now - s.seenAt > kHandStale) {
            // Lost: the pose holds, out of range, and the chord lets go after its own wait.
            s.state.tracked = false;
            s.lastHeld = 0, s.menuChord = false;   // the next chord starts afresh: palm up or not as it is then
            HandSample lost;
            lost.t = now;
            if (!s.chords.Update(lost)) {
                std::memset(s.state.pressed, 0, sizeof s.state.pressed);
                s.stick = StickTracker();
                s.state.stickX = s.state.stickY = 0, s.state.stickTouched = false;
            }
        }
        Aim(s, now);
        Connect(s, now);
        SendButtons(s, now);
    }
}

// The hand's buttons: its chords' to the pointer helper, for what Frametop maps them to, and to SteamVR
// those Frametop doesn't take for itself. The right pinch's click is SteamVR's right click only: no chord
// pressed the thumbstick.
void HandControllers::SendButtons(Side &s, double now) {
    const bool right = &s == &side_[1];
    bool chord[kBtnCount];
    std::copy(std::begin(s.state.pressed), std::end(s.state.pressed), chord);
    if (s.stick.RightClick()) chord[int(Btn::Thumbstick)] = false;
    if (buttonLink_.Begins(right, s.state.connected, chord)) takenAt_ = 0, CheckTaken(now);   // (whose press it is holds until it's let go)
    buttonLink_.Update(right, s.state.connected, chord, now);
    HandState steam = s.state;
    for (int i = 0; i < kBtnCount; ++i)
        if (chord[i] && !buttonLink_.ForSteamVR(right, Btn(i))) steam.pressed[i] = false;
    s.device.Update(steam);
}

// A seen hand's pose at now, every SteamVR frame: the aim filter on its way to the newest tracker
// frame, with its velocity and that frame's age, so SteamVR moves it on to when it's shown (motion.h).
// A hand scrolling keeps the aim it began with: the laser stays on what it scrolls while the hand moves.
void HandControllers::Aim(Side &s, double now) {
    if (s.stick.Scrolling() != s.scrolling) {
        s.scrolling = !s.scrolling;
        s.scrollRaw = s.state.raw;
        s.motion.Reset();   // the aim held, or back on the hand: a jump, not motion
        if (!s.scrolling) scrollLink_.End(s.device.Id(), s.scrollId);
    }
    if (now - s.seenAt > kHandStale) {
        s.motion.Reset();
    } else {
        const bool right = &s == &side_[1];
        const Pose aim = s.heldAim ? HeldAim(aim_.HeldAt(right, now), TrimFor(right), right) : aim_.AimAt(right, now);
        s.state.raw = s.scrolling ? s.scrollRaw : aim * Inverse(TipOffset(right));
        s.motion.Sample(s.state.raw, now);
    }
    s.state.velocity = s.motion.Velocity(now);
    s.state.age = s.motion.Offset(now);
}

// Whether a side's controller is in SteamVR (see the top), changing at most once in kMinFlipS.
void HandControllers::Connect(Side &s, double now) {
    const bool want = Wanted(gate_, tracking_, s.otherHeld, s.state.connected);
    if (want == s.state.connected || now - s.flippedAt < kMinFlipS || frozen_) return;
    const int flips = side_[0].device.Flips() + side_[1].device.Flips() + 1;
    if (flips > kFlipsStop) {
        frozen_ = true;
        VRDriverLog()->Log("ft_pointer: the hand controllers have moved a hand role 150 times since SteamVR started; "
                           "they stay as they are until it restarts, before SteamVR stops loading bindings");
        return;
    }
    s.state.connected = want;
    s.flippedAt = now;
    if (!want) {
        s.chords.Reset();
        std::memset(s.state.pressed, 0, sizeof s.state.pressed);
        s.stick = StickTracker();
        s.state.stickX = s.state.stickY = 0, s.state.stickTouched = false;
        s.lastHeld = 0, s.menuChord = false;   // as a lost hand: a pinch held across it starts over
    }
    if (flips == kFlipsWarn)
        VRDriverLog()->Log("ft_pointer: the hand controllers have moved a hand role 100 times since SteamVR started; "
                           "SteamVR stops loading bindings near 185 (pointer/driver/hands/README.md)");
}

void HandControllers::CheckGate(double now) {
    if (now - gateAt_ < 0.5) return;
    gateAt_ = now;
    // A VR game has the view (the input relay: a game runs, the dashboard closed): the hands aim as
    // held controllers, not along the shoulder's ray (rayaim.h).
    // The Hands page's pose guide holds them that way everywhere, to see the trim (heldpose.h).
    const std::string dir = fh::RuntimeDir();
    const bool game = access((dir + "/game-aim").c_str(), F_OK) == 0;
    // the guide's flag only while Settings keeps it fresh (poseguide.h's kStale): one left by a Settings that
    // died doesn't hold the hands as a game's controllers everywhere
    struct stat gst;
    const bool guide = stat((dir + "/pose-guide").c_str(), &gst) == 0 &&
                       std::difftime(std::time(nullptr), gst.st_mtime) < kGuideStale;
    inGame_ = access((dir + "/in-game").c_str(), F_OK) == 0;
    if (game != gameAim_ || guide != guide_) {
        gameAim_ = game, guide_ = guide;
        VRDriverLog()->Log(guide ? "ft_pointer: hand controllers aim as held controllers (the pose guide is up)"
                           : game ? "ft_pointer: hand controllers aim as held controllers (a VR game has the view)"
                                  : "ft_pointer: hand controllers aim along the hand ray");
    }
    const bool on = access((fh::RuntimeDir() + "/controllers").c_str(), F_OK) == 0;
    if (on == gate_) return;
    gate_ = on;
    VRDriverLog()->Log(on ? "ft_pointer: hand controllers on (HANDS_CONTROLLERS)" : "ft_pointer: hand controllers off");
}

void HandControllers::CheckMap(double now) {
    if (now - mapAt_ < 1.0) return;
    mapAt_ = now;
    const std::string path = MapPath();
    struct stat st;
    const bool there = stat(path.c_str(), &st) == 0;
    const int64_t mtime = there ? MtimeNs(st) : 0;
    const off_t size = there ? st.st_size : -2;
    if (mtime == mapMtime_ && size == mapSize_) return;
    mapMtime_ = mtime, mapSize_ = size;
    std::string text;
    if (there) {
        std::ifstream f(path);
        std::stringstream ss;
        ss << f.rdbuf();
        text = ss.str();
    }
    std::vector<std::string> errors;
    map_ = ParseButtonMap(text, &errors);
    for (const std::string &e : errors) VRDriverLog()->Log(("ft_pointer: hand-buttons.conf " + e).c_str());
    VRDriverLog()->Log(there ? "ft_pointer: hand buttons from ~/.config/frametop/hand-buttons.conf"
                             : "ft_pointer: hand buttons: the defaults");
    for (int r = 0; r < 2; ++r) side_[r].chords.SetMapped(map_.Chords(r));
}

// The hands typing holds back (typinggate.h), as often as the cameras see the hands: the helper's file and its age.
// (Ten times a second until 2026-12-20: a hand going down to the keys could pinch once before it was held back.)
void HandControllers::CheckTyping(double now) {
    if (now - typingAt_ < 0.03) return;
    typingAt_ = now;
    std::string text;
    const double age = HelperFile("typing", &text);
    if (!typing_.Set(text, age) || !gate_) return;
    auto which = [](const bool b[2]) { return b[0] && b[1] ? "both hands" : b[0] ? "left hand" : b[1] ? "right hand" : "neither hand"; };
    char line[200];
    std::snprintf(line, sizeof line, "ft_pointer: typing holds back the %s, Frametop's pointer quiets the %s: out of range, nothing pressed",
                  which(typing_.held), which(typing_.quiet));
    VRDriverLog()->Log(line);
}

// The buttons Frametop takes for itself (conf/handbuttons.h), as often.
void HandControllers::CheckTaken(double now) {
    if (now - takenAt_ < 0.1) return;
    takenAt_ = now;
    std::string text;
    const double age = HelperFile("taken", &text);
    buttonLink_.Taken(text, age);
}

// The held aim's trim (heldpose.h), whether touches meet (touch.h) and the scroll's speed from
// frametop.conf, when it changes (checked once a second).
void HandControllers::CheckConf(double now) {
    if (now - confAt_ < 1.0) return;
    confAt_ = now;
    const std::string path = ft_conf::Path();
    struct stat st;
    const bool there = stat(path.c_str(), &st) == 0;
    const int64_t mtime = there ? MtimeNs(st) : 0;
    const off_t size = there ? st.st_size : -2;
    if (mtime == confMtime_ && size == confSize_) return;
    confMtime_ = mtime, confSize_ = size;
    const auto conf = ft_conf::Read(path);
    const bool meet = ft_conf::Double(conf, "HANDS_TOUCH_MEET", 1) != 0;
    if (meet != touch_.on) {
        touch_.on = meet;
        VRDriverLog()->Log(meet ? "ft_pointer: thumb and finger touches meet on the avatar"
                                : "ft_pointer: thumb and finger touches as tracked (HANDS_TOUCH_MEET=0)");
    }
    scrollRate_ = ft_conf::Double(conf, "POINTER_RAY_SCROLL", 1);
    CheckTaps(conf);
    const PoseTrim t{ft_conf::Double(conf, "HANDS_GAME_TILT", 0),    ft_conf::Double(conf, "HANDS_GAME_TURN", 0),
                     ft_conf::Double(conf, "HANDS_GAME_ROLL", 0),    ft_conf::Double(conf, "HANDS_GAME_FORWARD", 0),
                     ft_conf::Double(conf, "HANDS_GAME_INWARD", 0),  ft_conf::Double(conf, "HANDS_GAME_UP", 0)};
    if (t == trim_) return;
    trim_ = t;
    if (!games_.pose().found)
        for (Side &s : side_) s.motion.Reset();   // the held aim moved: a jump, not motion
    char line[200];
    std::snprintf(line, sizeof line,
                  "ft_pointer: held hand pose: tilt %g, turn %g, roll %g degrees; forward %g, inward %g, up %g mm", t.tilt,
                  t.turn, t.roll, t.forward, t.inward, t.up);
    VRDriverLog()->Log(line);
}

// Each finger's tap press and release distances (conf/fttaps.h) for both hands' chords.
void HandControllers::CheckTaps(const std::map<std::string, std::string> &conf) {
    const ChordParams def;
    for (int f = 0; f < ft_taps::kFingers; ++f) {
        const ft_taps::Distances d = ft_taps::Read(conf, f, {def.begin_m[f], def.end_m[f]});
        if (d == taps_[f]) continue;
        taps_[f] = d;
        for (Side &s : side_) s.chords.SetTap(f, d.press, d.release);
        char line[160];
        std::snprintf(line, sizeof line, "ft_pointer: %s taps press at %.0f mm and let go at %.0f mm", ft_taps::kFingerName[f],
                      d.press * 1000, d.release * 1000);
        VRDriverLog()->Log(line);
    }
}

// The running game's own trims (gamepose.h), four times a second, so a game key's nudge shows at once.
void HandControllers::CheckGamePose(double now) {
    if (now - gamePoseAt_ < 0.25) return;
    gamePoseAt_ = now;
    if (!games_.Check(fh::RuntimeDir() + "/game-app", GamePosesPath(), inGame_)) return;
    for (Side &s : side_) s.motion.Reset();   // the held aim moved: a jump, not motion
    const GamePose &g = games_.pose();
    if (!g.found) {
        VRDriverLog()->Log("ft_pointer: held hand pose: frametop.conf's (no pose of the game's own)");
        return;
    }
    char line[400];
    std::snprintf(line, sizeof line,
                  "ft_pointer: held hand pose for %s: left tilt %g, turn %g, roll %g, forward %g, inward %g, up %g; "
                  "right tilt %g, turn %g, roll %g, forward %g, inward %g, up %g",
                  games_.key().c_str(), g.hand[0].tilt, g.hand[0].turn, g.hand[0].roll, g.hand[0].forward,
                  g.hand[0].inward, g.hand[0].up, g.hand[1].tilt, g.hand[1].turn, g.hand[1].roll, g.hand[1].forward,
                  g.hand[1].inward, g.hand[1].up);
    VRDriverLog()->Log(line);
}

void HandControllers::ReadHands(double now) {
    static fh_hands_v2_t copy;
    if (!hands_.Read(&copy, sizeof copy, offsetof(fh_hands_t, seq))) return;
    if (copy.v1.seq == seq_ && hands_.opens == opens_) return;
    seq_ = copy.v1.seq, opens_ = hands_.opens;
    tracker_.Frame(now);
    if (copy.v1.version < 2 || hands_.Size() < sizeof(fh_hands_v2_t)) return;   // no skeleton in it

    // The head when the cameras took the frames.
    const double capture = double(copy.v1.capture_ns) * 1e-9;
    const double age = std::fmin(0.2, std::fmax(0.0, now - capture));
    TrackedDevicePose_t hmd{};
    VRServerDriverHost()->GetRawTrackedDevicePoses(float(-age), &hmd, 1);
    if (!hmd.bPoseIsValid) return;
    const Pose head = PoseOf(hmd.mDeviceToAbsoluteTracking);

    // Each hand's joints, and the body model turned toward the wrists seen (rayaim.h).
    HandJoints hands[FH_HANDS_MAX_HANDS];
    Vec3 wrists[FH_HANDS_MAX_HANDS];
    int n = 0;
    for (uint32_t k = 0; k < copy.v1.nhands && k < FH_HANDS_MAX_HANDS; ++k) {
        const fh_hand_fit_t &fit = copy.fits[k];
        if (!(fit.flags & FH_FIT_VALID)) continue;
        HandJoints &h = hands[n];
        h.right = fit.flags & FH_FIT_RIGHT;
        bool finite = true;   // a bad frame from ft-hands never reaches SteamVR as a valid pose
        for (int j = 0; j < 21; ++j) {
            const fh_joint_t &jt = fit.joints[j];
            for (int c = 0; c < 4; ++c) finite = finite && std::isfinite(jt.q[c]) && (c == 3 || std::isfinite(jt.p[c]));
            h.joint[j] = {{jt.p[0], jt.p[1], jt.p[2]}, Normalized({jt.q[3], jt.q[0], jt.q[1], jt.q[2]})};
        }
        if (!finite) continue;
        wrists[n++] = Apply(head, h.joint[0].p);
    }
    aim_.Body(capture, head, wrists, n);

    for (int k = 0; k < n; ++k) {
        const HandJoints &h = hands[k];
        Side &s = side_[h.right ? 1 : 0];
        const Vec3 knuckles = Apply(head, (h.joint[5].p + h.joint[9].p) * 0.5);
        const Vec3 thumbSide = Rotate(head.q, h.joint[5].p - h.joint[17].p);
        const bool trigger = s.state.pressed[int(Btn::Trigger)];
        // in a game: held as a controller, pointing where the fist points, trimmed (heldpose.h)
        const bool heldAim = gameAim_ || guide_;
        const Pose aim = heldAim ? HeldAim(aim_.Held(h.right, head * HeldFrame(h), capture, now, trigger), TrimFor(h.right), h.right)
                                 : aim_.Aim(h.right, knuckles, thumbSide, capture, now, trigger);
        s.ctl = ToController(h, head, &aim);
        double near[4];   // a thumb touching a finger meets it on the avatar too (touch.h)
        TouchWeights(h, touch_, near);
        MeetTouches(s.ctl, near, touch_);
        if (heldAim != s.heldAim) s.motion.Reset();   // the desktop's ray to the held aim: a jump, not motion
        s.heldAim = heldAim;
        s.motion.Frame(capture, now);
        s.seenAt = now;
        s.state.raw = s.ctl.raw;
        s.state.haveBones = true;
        std::memcpy(s.state.bones, s.ctl.bones, sizeof s.state.bones);
        s.palmUp = PalmUp(h, s.palmUp);
        s.chords.SetGunGrip(gameAim_);
        s.chords.SetLoose(!gameAim_ && map_.For(h.right, kIndex | kMiddle) == Btn::Stick ? kIndex | kMiddle : 0);
        // a hand on a real keyboard is out of range and lets go of its chord at once (typinggate.h);
        // not in a game, where the guard's desk and keyboard don't apply. A hand Frametop's pointer
        // quiets (gaze mode, its Frametop ray on a Frametop panel) the same, never in a game.
        const bool typing = (typing_.held[h.right ? 1 : 0] && !gameAim_) || (typing_.quiet[h.right ? 1 : 0] && !inGame_);
        if (typing && !s.typing) s.chords.Reset();
        s.typing = typing;
        s.state.tracked = !typing;
        // a hand resting low starts no chord, but in a game (a holster at the hip): chords.h, "Quiet"
        const double below = head.p.y - knuckles.y;
        const bool lowered = s.lowered.Update(below) && !gameAim_;
        s.chords.SetQuiet(lowered || typing);
        const int held = s.chords.Update(SampleOf(h.joint, capture));
        if (s.chords.HeldBack() && gate_ && !typing) {
            char line[120];
            std::snprintf(line, sizeof line, "ft_pointer: %s hand: lowered (%.2f m below the eyes): no chord", h.right ? "right" : "left",
                          below);
            VRDriverLog()->Log(line);
        }
        Press(s, held, s.chords.Tapped(), head, capture);
    }
}

// The buttons a held chord presses, and the drag stick.
void HandControllers::Press(Side &s, int held, bool tapped, const Pose &head, double t) {
    const bool right = &s == &side_[1];
    // a gun grip's trigger comes on top of the fist (chords.h): each presses its own button
    const int extra = held & kFist ? held & ~kFist : 0;
    // in a VR game, index to thumb with the palm toward the eyes is the Steam button (palmup.h), for
    // as long as that chord is held
    if (held != s.lastHeld) s.menuChord = held == kIndex && s.palmUp && inGame_, s.lastHeld = held;
    const Btn b = s.menuChord ? Btn::System : map_.For(right, extra ? kFist : held);
    const bool rightPinch = !gameAim_ && RightPinch(held, b);   // (a right click or a scroll: buttonmap.h)
    const bool stick = b == Btn::Stick || rightPinch;
    if (held != s.logged && gate_) {
        // Each chord as it closes, and what it pressed: what a game was given (pointer/driver/hands/README.md).
        if (held) {
            std::string line = std::string("ft_pointer: ") + (right ? "right" : "left") + " hand: " + ChordName(held) +
                               (s.menuChord ? " (palm up)" : "") + " -> " + (rightPinch ? "right click, or scroll" : ButtonLabel(b)) + (tapped ? " (tap)" : "") + (s.state.connected ? "" : " (not connected)");
            VRDriverLog()->Log(line.c_str());
        }
        s.logged = held;
    }
    // a fist that took the chord over, or a real keyboard's hand: the chord ended, but nobody tapped it
    if ((held & kFist) || s.typing) s.stick = StickTracker();
    // (up: a wheel's down, so the content goes with the hand)
    s.stick.Update(stick && !tapped, s.ctl.aim.p, Rotate(head.q, {0, 0, -1}), t, !gameAim_, -scrollRate_, rightPinch);
    if (s.stick.Scrolling()) {
        if (!s.scrolling) s.scrollId = scrollLink_.Begin();   // (Aim, next, sees it began)
        scrollLink_.Move(s.device.Id(), s.scrollId, s.stick.DragX(), s.stick.DragY(), scrollRate_);
    }
    if (stick && tapped && (gameAim_ || rightPinch)) s.stick.Tap(rightPinch);
    std::memset(s.state.pressed, 0, sizeof s.state.pressed);
    if (b != Btn::None && !stick) s.state.pressed[int(b)] = true;
    if (const Btn e = extra ? map_.For(right, extra) : Btn::None; e != Btn::None && e != Btn::Stick) s.state.pressed[int(e)] = true;
    if (s.stick.Click()) s.state.pressed[int(Btn::Thumbstick)] = true;
    s.state.stickX = s.stick.X(), s.state.stickY = s.stick.Y(), s.state.stickTouched = s.stick.Touched();
}

// Whether a real controller is in each hand (held.h), ten times a second.
void HandControllers::CheckOtherControllers(double now) {
    if (now - othersAt_ < 0.1) return;
    othersAt_ = now;
    auto props = VRProperties();
    if (now - othersLookedAt_ >= 1.0) {
        // Which devices are real controllers, and of which side: not the 3D mouse, not a bare hand
        // (ours, or UmeFrame's: conf/vrdevices.h).
        othersLookedAt_ = now;
        for (uint32_t i = 1; i < k_unMaxTrackedDeviceCount; ++i) {
            int side = -1;
            if (i != side_[0].device.Id() && i != side_[1].device.Id()) {
                const PropertyContainerHandle_t c = props->TrackedDeviceToPropertyContainer(i);
                ETrackedPropertyError err;
                if (props->GetInt32Property(c, Prop_DeviceClass_Int32, &err) == TrackedDeviceClass_Controller &&
                    ftdev::IsHeld(props->GetStringProperty(c, Prop_ControllerType_String, &err).c_str(),
                                  props->GetStringProperty(c, Prop_ModelNumber_String, &err).c_str())) {
                    const int32_t hint = props->GetInt32Property(c, Prop_ControllerRoleHint_Int32, &err);
                    side = hint == TrackedControllerRole_LeftHand ? 0 : hint == TrackedControllerRole_RightHand ? 1 : 2;
                }
            }
            if (side != others_[i].side) others_[i] = Other(), others_[i].side = side;
        }
    }
    static TrackedDevicePose_t poses[k_unMaxTrackedDeviceCount];
    VRServerDriverHost()->GetRawTrackedDevicePoses(0, poses, k_unMaxTrackedDeviceCount);
    bool held[2] = {false, false};
    for (uint32_t i = 1; i < k_unMaxTrackedDeviceCount; ++i) {
        Other &o = others_[i];
        if (o.side < 0) continue;
        const TrackedDevicePose_t &p = poses[i];
        const bool tracked = p.bPoseIsValid && p.bDeviceIsConnected && p.eTrackingResult == TrackingResult_Running_OK;
        const auto &m = p.mDeviceToAbsoluteTracking.m;
        const Vec3 at{m[0][3], m[1][3], m[2][3]}, forward{m[0][2], m[1][2], m[2][2]};
        const Vec3 v{p.vVelocity.v[0], p.vVelocity.v[1], p.vVelocity.v[2]};
        for (int r = 0; r < 2; ++r) {
            if (o.side != 2 && o.side != r) continue;
            const Side &s = side_[r];
            const bool seen = now - s.seenAt <= kHandStale;
            held[r] = o.held[r].Update(now, tracked, at, forward, md::Length(v), seen, s.ctl.palm) || held[r];
        }
    }
    for (int r = 0; r < 2; ++r) {
        Side &s = side_[r];
        if (held[r] != s.otherHeld)
            VRDriverLog()->Log(held[r] ? (r ? "ft_pointer: a controller is in the right hand" : "ft_pointer: a controller is in the left hand")
                                       : (r ? "ft_pointer: the right hand is free" : "ft_pointer: the left hand is free"));
        s.otherHeld = held[r];
    }
}

}  // namespace fthand
