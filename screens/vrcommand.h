// What vrcommand.cpp's commands use of vr.cpp, and the command handlers that stay in vr.cpp beside the
// state they change. Only vr.cpp and vrcommand.cpp include it, so these names stay out of vr.cpp's
// other parts (vrpanel.h).
#pragma once
#include "vrpanel.h"

namespace universefix { enum class Kind; }   // universefix.h
namespace ftscene { enum class Kind; }      // ../conf/vrscene.h

namespace ftvr {

extern Mode g_mode;               // when the panels show (MODE)
extern Lasers g_lasers;           // when controllers' lasers work the panels (LASERS)
extern unsigned g_switchGen;      // bumped when the hide/show switch's meaning changes
extern double g_wristAngle;       // a pinned panel shows while you see its front within this
extern double g_gestureAngle;     // gesture mode: look within this of the controller
extern std::string g_gestureHand; // ...that hand's
extern ftscene::Kind g_scene;     // what SteamVR's scene app is
extern bool g_catcherShown;       // the catcher panel is up
extern bool g_carryTurnOn;        // the helper told "carry turn on"
const char *ModeName();
const char *LasersName();
const char *DragName(Drag d);
const char *HandName(vr::TrackedDeviceIndex_t i);
vr::TrackedDeviceIndex_t HandDevice(const char *hand);   // "left" / "right"
void UpdateLasers();
void Pin(Screen &s, vr::TrackedDeviceIndex_t dev, const Mat &rel);
bool PinAt(Screen &s, vr::TrackedDeviceIndex_t dev, const Mat &p);
void WaitForDash(Screen &s, const Mat &p, const Mat *rel);   // on the dashboard once it first opens: at p until then
Mat HeadRel(const Screen &s);
uint64_t ReadUniverse();                       // SteamVR's universe, read now
universefix::Kind UniverseKind(uint64_t id);
bool SteamInFront();
void SteamVRSays(bool pad, uint32_t app, unsigned hands);   // ft-dashpatch's word: Gamepad mode, a theater game, each hand's own
void SpinToFront(int i);   // typing goes to panel i, as after a spin to it
// ft_vr_command's handlers that live beside their state in vr.cpp
void HelperWordCommand(vrcmd::Verb verb, vrcmd::Cmd &parsed, const char *cmd, char *reply, int size);
void HandFeatureCommand(vrcmd::Verb verb, vrcmd::Cmd &parsed, const char *cmd, char *reply, int size);
void CutoutsCommand(vrcmd::Verb verb, vrcmd::Cmd &parsed, const char *cmd, char *reply, int size);
void FloatCommand(vrcmd::Verb verb, vrcmd::Cmd &parsed, const char *cmd, char *reply, int size);   // floating windows
void SpinCommand(const char *arg, char *reply, int size);                                          // the lazy susan
void ShiftCommand(vrcmd::Verb verb, const vrcmd::Cmd &c, char *reply, int size);                   // the room's shift
void RefreshPoses();   // this moment's poses, before a command reads them

}  // namespace ftvr
