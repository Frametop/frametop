// What SteamVR's scene app is: none, a VR game on the Frame, Steam Link's client streaming a
// PC's SteamVR (DEE-346), or a VR app on the Frame that isn't a game.
//
// On the Frame, Steam Link's client (`vrlink`, app key "vrlink.client") is the one scene app while
// a PC streams, whether or not the PC runs a game. Treating it as a game hid and paused Frametop
// for the whole session. So a Steam Link session counts as a game only while the PC runs one and
// Frametop should give way to it: the input relay decides that (input/pc_game.py, from the PC
// host's answer and the "pc_games" setting) and says so in $XDG_RUNTIME_DIR/frametop-pcgame,
// whose first byte is '1'. The file is rewritten every few seconds while it holds; one older
// than kPcGameStale seconds (a relay that stopped) is ignored.
//
// A VR app driven by its menus, such as a video player, isn't a game either (user, 2026-12-14:
// FramePlayerX hid the palm menu, drew no hands, and the hands were held as its controllers, their
// aim pointing up from the hand). frametop.conf's NOT_GAMES names them: SteamVR app keys,
// comma-separated, with * and ? wildcards. Frametop doesn't give way to one: nothing pauses or
// hides, the hands are drawn and keep the dashboard's ray, and the palm menu stays.
//
// Nor is SteamVR's own Room View a scene app here. Its XRService draws it, and on one boot SteamVR
// made that process the scene app for good ("Changing app type from VRApplication_RoomView to
// VRApplication_Scene", 2026-12-21): Frametop took it for a game and wouldn't start, with nothing
// running (user: "it looks like frame top got uninstalled").
//
// Header only. ftscene::Classify needs <openvr.h> and an initialized VRApplications();
// the rest is plain C++ so tests can use it.
#pragma once

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fnmatch.h>
#include <string>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "ft_conf.h"

namespace ftscene {

enum class Kind { None, Game, Link, App };

constexpr const char *kLinkKey = "vrlink.client";
constexpr const char *kRoomViewKey = "system.generated.xrservice";
constexpr double kPcGameStale = 15.0;

inline const char *Name(Kind k) {
    return k == Kind::None ? "none" : k == Kind::Game ? "game" : k == Kind::Link ? "link" : "app";
}

// Whether a scene app with this app key, or (when SteamVR doesn't know the key) this process
// name from /proc/PID/comm, is Steam Link's client.
inline bool IsLink(const char *appKey, const char *comm) {
    if (appKey && *appKey) return !std::strcmp(appKey, kLinkKey);
    return comm && !std::strncmp(comm, "vrlink", 6);
}

// Whether it's SteamVR's Room View: XRService, by the app key SteamVR makes up for it, or (when it
// has none) by its process name, which its main thread changes to "XRServiceLoopTh".
inline bool IsRoomView(const char *appKey, const char *comm) {
    if (appKey && *appKey) return !std::strcmp(appKey, kRoomViewKey);
    return comm && !std::strncmp(comm, "XRService", 9);
}

inline std::string ProcComm(uint32_t pid) {
    char path[64], buf[64] = {};
    std::snprintf(path, sizeof path, "/proc/%u/comm", pid);
    FILE *f = std::fopen(path, "r");
    if (!f) return {};
    const size_t n = std::fread(buf, 1, sizeof buf - 1, f);
    std::fclose(f);
    std::string s(buf, n);
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
    return s;
}

inline std::string PcGamePath() {
    const char *run = std::getenv("XDG_RUNTIME_DIR");
    return std::string(run && *run ? run : "/tmp") + "/frametop-pcgame";
}

// The relay's word, read from `path` at wall time `now` (seconds): a fresh file starting with '1'.
inline bool PcGameAt(const std::string &path, double now) {
    struct stat st{};
    if (stat(path.c_str(), &st) != 0) return false;
    const double mtime = st.st_mtim.tv_sec + st.st_mtim.tv_nsec / 1e9;
    if (now - mtime > kPcGameStale) return false;
    FILE *f = std::fopen(path.c_str(), "r");
    if (!f) return false;
    const int c = std::fgetc(f);
    std::fclose(f);
    return c == '1';
}

inline bool PcGame() {
    timespec ts{};
    clock_gettime(CLOCK_REALTIME, &ts);
    return PcGameAt(PcGamePath(), ts.tv_sec + ts.tv_nsec / 1e9);
}

// Whether Frametop gives way as it does for a game: a game on the Frame, or a PC game over Steam
// Link that the relay says to give way to. Never to an app that isn't a game.
inline bool GivesWay(Kind k, bool pcGame) { return k == Kind::Game || (k == Kind::Link && pcGame); }

// Even a video player needs controller input while no one is aiming at the desktop.
// Steam Link without a PC game keeps its usual desktop lasers.
inline bool SceneNeedsInput(Kind k, bool givingWay) { return givingWay || k == Kind::App; }

// Whether appKey matches one of patterns (NOT_GAMES' value: comma-separated, spaces around each
// one ignored, * and ? wildcards); an empty key matches none.
inline bool NotGameIn(const std::string &patterns, const char *appKey) {
    if (!appKey || !*appKey) return false;
    for (size_t start = 0; start <= patterns.size();) {
        size_t end = patterns.find(',', start);
        if (end == std::string::npos) end = patterns.size();
        const size_t a = patterns.find_first_not_of(" \t", start);
        const size_t b = patterns.find_last_not_of(" \t", end ? end - 1 : 0);
        if (a != std::string::npos && a < end && b >= a && fnmatch(patterns.substr(a, b - a + 1).c_str(), appKey, 0) == 0)
            return true;
        start = end + 1;
    }
    return false;
}

// Whether the app with this key isn't a game, as frametop.conf's NOT_GAMES (or FT_NOT_GAMES) has it now.
inline bool NotGame(const char *appKey) {
    return appKey && *appKey && NotGameIn(ft_conf::Setting("NOT_GAMES", ""), appKey);
}

inline Kind SceneKind(const char *key, const char *comm) {
    if (IsRoomView(key, comm)) return Kind::None;
    const Kind k = IsLink(key, comm) ? Kind::Link : Kind::Game;
    return k == Kind::Game && NotGame(key) ? Kind::App : k;
}

}  // namespace ftscene

// Include after <openvr.h> to get Classify().
#if defined(_OPENVR_API)
namespace ftscene {
// The scene app now (one IVRApplications call, plus one more when there is a scene), and its app
// key in appKey when asked ("" when there's none, or SteamVR doesn't know it).
inline Kind Classify(std::string *appKey = nullptr) {
    if (appKey) appKey->clear();
    const uint32_t pid = vr::VRApplications()->GetCurrentSceneProcessId();
    if (!pid) return Kind::None;
    char key[vr::k_unMaxApplicationKeyLength] = {};
    if (vr::VRApplications()->GetApplicationKeyByProcessId(pid, key, sizeof key) != vr::VRApplicationError_None)
        key[0] = 0;
    const Kind kind = SceneKind(key, ProcComm(pid).c_str());
    if (appKey && kind != Kind::None) *appKey = key;
    return kind;
}

// An app's name as SteamVR shows it ("" when it has none).
inline std::string AppName(const std::string &appKey) {
    char name[256] = {};
    vr::EVRApplicationError err = vr::VRApplicationError_None;
    vr::VRApplications()->GetApplicationPropertyString(appKey.c_str(), vr::VRApplicationProperty_Name_String, name,
                                                       sizeof name, &err);
    return err == vr::VRApplicationError_None ? std::string(name) : std::string();
}
}  // namespace ftscene
#endif
