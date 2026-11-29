// A PC streaming into the headset through Steam, and what that does to gamescope's windows.
//
// Two streams count. Remote Play (a flat game from a PC, what Steam Link streams): Steam runs its
// `streaming_client` for the session, which draws the stream on a SteamVR overlay of its own and
// connects to SteamVR as an overlay app. Steam didn't start it through SteamVR, so SteamVR names it
// after its program, `system.generated.streaming_client`, and keeps its pid under that key while it
// runs (vrserver.txt: "SetApplicationPid appkey=system.generated.streaming_client", cleared when it
// exits; SteamVR 2.19.5, 2026-11-29). And a PC's SteamVR over Steam Link, whose client is SteamVR's
// scene app for the session (../conf/vrscene.h).
//
// While either runs, the windows in SteamOS's gamescope session are gamescope's and Steam's own
// again: the gamescope apps (gsforward.h, GSAPP_PANELS) and Steam's windows (steamwin.h,
// STEAM_DASH_PANEL) get no Frametop panels, whatever their settings say, and they come back when the
// stream ends (user, 2026-11-29: forwarded during a stream "is just too janky").
//
// Header only, plain C++: screens/tests/pcstream-test.cpp. vrpcstream.cpp asks SteamVR and switches.
#pragma once

namespace pcstream {

enum class Kind { None, RemotePlay, SteamVr };

// SteamVR's app key for Steam's Remote Play client.
constexpr const char *kRemotePlayKey = "system.generated.streaming_client";

// What streams: Remote Play's client runs, or Steam Link's client is the scene app.
inline Kind Of(bool remotePlayRuns, bool linkIsScene) {
    return remotePlayRuns ? Kind::RemotePlay : linkIsScene ? Kind::SteamVr : Kind::None;
}

inline const char *Name(Kind k) {
    return k == Kind::RemotePlay ? "Remote Play" : k == Kind::SteamVr ? "SteamVR over Steam Link" : "none";
}

// Whether windows are Frametop's panels: their setting is on and nothing streams.
inline bool Forwards(bool setting, Kind stream) { return setting && stream == Kind::None; }

// Why they are or aren't, for the log: the stream when one decides it, else the setting's name.
inline const char *Why(Kind stream, const char *setting) {
    return stream == Kind::RemotePlay ? "a PC streams over Remote Play"
           : stream == Kind::SteamVr ? "a PC's SteamVR streams over Steam Link"
           : setting;
}

}  // namespace pcstream
