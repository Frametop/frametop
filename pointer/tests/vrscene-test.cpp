// conf/vrscene.h without SteamVR: which scene apps are Steam Link's client, which aren't games
// (NOT_GAMES), and the relay's PC game flag (fresh, stale, "0", missing). pointer/tests/vrscene-test.cpp
#include "conf/vrscene.h"

#include <cstdio>
#include <string>

static int failures = 0;
static void Check(const char *label, bool got, bool want) {
    std::printf("%s%s\n", got == want ? "ok    " : "FAIL  ", label);
    if (got != want) ++failures;
}

int main() {
    using ftscene::Kind;
    Check("app key vrlink.client: Steam Link", ftscene::IsLink("vrlink.client", "anything"), true);
    Check("another app key: a game", ftscene::IsLink("steam.app.620980", "vrlink"), false);
    Check("no key, process vrlink: Steam Link", ftscene::IsLink("", "vrlink"), true);
    Check("no key, another process: a game", ftscene::IsLink("", "BeatSaber"), false);
    Check("no key, no process: a game", ftscene::IsLink(nullptr, nullptr), false);

    Check("SteamVR's Room View by its key: no scene app", ftscene::SceneKind("system.generated.xrservice", "XRServiceLoopTh") == Kind::None, true);
    Check("...by its process, without a key", ftscene::SceneKind("", "XRServiceLoopTh") == Kind::None, true);
    Check("...so Frametop stays, lasers and all",
          !ftscene::GivesWay(ftscene::SceneKind("system.generated.xrservice", ""), true), true);
    Check("a game's key beats the process name", ftscene::SceneKind("steam.app.42", "XRService") == Kind::Game, true);
    Check("a game gives way", ftscene::GivesWay(Kind::Game, false), true);
    Check("Steam Link alone: Frametop stays", ftscene::GivesWay(Kind::Link, false), false);
    Check("Steam Link with a PC game: gives way", ftscene::GivesWay(Kind::Link, true), true);
    Check("no scene app: stays, whatever the flag", ftscene::GivesWay(Kind::None, true), false);
    Check("an app that isn't a game: stays, whatever the flag", ftscene::GivesWay(Kind::App, true), false);

    const std::string fpx = "system.generated.openxr.frameplayerx.frameplayerx";
    Check("NOT_GAMES: a pattern with * matches", ftscene::NotGameIn("system.generated.openxr.frameplayerx.*", fpx.c_str()), true);
    Check("...and a whole key", ftscene::NotGameIn("steam.app.42", "steam.app.42"), true);
    Check("...not just its start", ftscene::NotGameIn("steam.app.42", "steam.app.421"), false);
    Check("...? is one character", ftscene::NotGameIn("steam.app.4?", "steam.app.42"), true);
    Check("...the second of a list, spaces round it", ftscene::NotGameIn(" steam.app.1 , steam.app.42 ", "steam.app.42"), true);
    Check("...empty entries match nothing", ftscene::NotGameIn(",, ,", "steam.app.42"), false);
    Check("...an empty list nothing", ftscene::NotGameIn("", "steam.app.42"), false);
    Check("...nor * an app SteamVR has no key for", ftscene::NotGameIn("*", ""), false);
    setenv("FT_NOT_GAMES", "system.generated.openxr.frameplayerx.*", 1);
    Check("NotGame reads FT_NOT_GAMES first", ftscene::NotGame(fpx.c_str()), true);
    Check("...a game isn't in it", ftscene::NotGame("steam.app.620980"), false);
    auto lasers = [](Kind k, bool pcGame = false) { return !ftscene::SceneNeedsInput(k, ftscene::GivesWay(k, pcGame)); };
    const Kind player = ftscene::SceneKind(fpx.c_str(), "player");
    Check("player keeps the desktop", player == Kind::App && !ftscene::GivesWay(player, false), true);
    Check("player keeps controllers away from panels", lasers(player), false);
    Check("desktop keeps lasers", lasers(Kind::None), true);
    Check("unlisted game keeps controllers", lasers(ftscene::SceneKind("steam.app.42", "game")), false);
    setenv("FT_NOT_GAMES", "*", 1);
    const Kind link = ftscene::SceneKind("vrlink.client", "client");
    Check("a wildcard still lets Steam Link follow the PC", link == Kind::Link && lasers(link) && !lasers(link, true), true);
    Check("unknown app keys still give way", ftscene::SceneKind("", "unknown") == Kind::Game, true);
    setenv("FT_NOT_GAMES", "", 1);
    Check("no exemptions by default", ftscene::SceneKind(fpx.c_str(), "player") == Kind::Game, true);
    unsetenv("FT_NOT_GAMES");

    char dir[] = "/tmp/vrscene-test-XXXXXX";
    if (!mkdtemp(dir)) return std::perror("mkdtemp"), 1;
    const std::string path = std::string(dir) + "/frametop-pcgame";
    Check("no file: no PC game", ftscene::PcGameAt(path, 1e9), false);
    auto write = [&](const char *text) {
        FILE *f = std::fopen(path.c_str(), "w");
        std::fputs(text, f);
        std::fclose(f);
    };
    struct stat st{};
    write("1\n");
    stat(path.c_str(), &st);
    const double t = st.st_mtim.tv_sec + st.st_mtim.tv_nsec / 1e9;
    Check("fresh \"1\": a PC game", ftscene::PcGameAt(path, t + 1), true);
    Check("\"1\" 16 s old: the relay stopped, ignored", ftscene::PcGameAt(path, t + 16), false);
    write("0\n");
    Check("fresh \"0\": none", ftscene::PcGameAt(path, t + 1), false);
    unlink(path.c_str());
    rmdir(dir);
    setenv("XDG_RUNTIME_DIR", "/run/user/1000", 1);
    Check("path in XDG_RUNTIME_DIR", ftscene::PcGamePath() == "/run/user/1000/frametop-pcgame", true);
    unsetenv("XDG_RUNTIME_DIR");
    Check("path without it: /tmp", ftscene::PcGamePath() == "/tmp/frametop-pcgame", true);
    Check("names", std::string(ftscene::Name(Kind::Link)) == "link" && std::string(ftscene::Name(Kind::None)) == "none" &&
                       std::string(ftscene::Name(Kind::App)) == "app", true);
    return failures ? 1 : 0;
}
