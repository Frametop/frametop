// pcstream.h: which stream from a PC runs, and that gamescope's windows are Frametop's panels only
// with their setting on and none running.
//   g++ -std=c++17 -Iscreens screens/tests/pcstream-test.cpp
#include "pcstream.h"

#include <cstdio>
#include <cstring>

using namespace pcstream;

static int failures = 0;
static void Check(const char *label, bool ok) {
    std::printf("%s%s\n", ok ? "ok    " : "FAIL  ", label);
    if (!ok) ++failures;
}

int main() {
    Check("nothing runs: no stream", Of(false, false) == Kind::None);
    Check("Remote Play's client runs: Remote Play", Of(true, false) == Kind::RemotePlay);
    Check("Steam Link's client is the scene app: SteamVR", Of(false, true) == Kind::SteamVr);
    Check("both: Remote Play", Of(true, true) == Kind::RemotePlay);

    Check("setting on, no stream: Frametop's panels", Forwards(true, Kind::None));
    Check("setting off, no stream: their own", !Forwards(false, Kind::None));
    Check("setting on, Remote Play: their own", !Forwards(true, Kind::RemotePlay));
    Check("setting on, SteamVR streamed: their own", !Forwards(true, Kind::SteamVr));
    Check("setting off, a stream: their own", !Forwards(false, Kind::RemotePlay));

    Check("no stream: the log names the setting", !std::strcmp(Why(Kind::None, "GSAPP_PANELS"), "GSAPP_PANELS"));
    Check("Remote Play: the log names it", std::strstr(Why(Kind::RemotePlay, "GSAPP_PANELS"), "Remote Play") != nullptr);
    Check("SteamVR streamed: the log names it", std::strstr(Why(Kind::SteamVr, "GSAPP_PANELS"), "Steam Link") != nullptr);

    // SteamVR names an app it didn't start after its program: Steam's is streaming_client
    Check("the key is SteamVR's for streaming_client", !std::strcmp(kRemotePlayKey, "system.generated.streaming_client"));

    if (failures) return std::printf("pcstream-test: %d failed\n", failures), 1;
    std::printf("pcstream-test: ok\n");
    return 0;
}
