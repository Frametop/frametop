// Float in World: a panel that stays shown inside a game (gamefloat.h has the rules and the why). Its row
// is in the bar's menu (panelmenu.h), or `gamefloat N on|off`. Paused or not, UpdateVisibility shows it,
// compositor.c goes on ticking at the display's rate while one shows (ft_vr_idle), and the relay hides the
// desktop instead of closing it for a game while one is set (ft_vr_game_floats, game_pause.py).
//   Not a remote display's or an app panel's: those stop for a game (remoteaway.h: two PC streams behind a
// game hung the GPU until it crashed). Nor Steam's own window, which Steam paints only with its tab open.
//   Each panel's is remembered by its key (TileKnown's: "screen:2", "app:ID"), as its size lock is, in
// ~/.config/frametop-gamefloat.txt, a line each, "KEY<TAB>on" ("off" once it was turned off again). A
// panel with no key yet keeps it for the session.
#include "vrpanel.h"
#include "gamefloat.h"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>

namespace ftvr {
namespace {

dashtiles::Memory g_floatMemory;         // key -> on, off
std::map<int, std::string> g_floatKey;   // panel -> its key (TileKnown's)

std::string FloatsPath() {
    const char *home = std::getenv("HOME");
    return std::string(home ? home : "/tmp") + "/.config/frametop-gamefloat.txt";
}

void WriteFloats() {
    const std::string path = FloatsPath(), tmp = path + ".tmp";
    std::FILE *f = std::fopen(tmp.c_str(), "w");
    if (!f) return (void)std::fprintf(stderr, "float in world: can't write %s\n", tmp.c_str());
    const std::string text = g_floatMemory.Text();
    const bool ok = std::fwrite(text.data(), 1, text.size(), f) == text.size();
    if (std::fclose(f) != 0 || !ok || std::rename(tmp.c_str(), path.c_str()) != 0)
        std::fprintf(stderr, "float in world: can't write %s\n", path.c_str());
}

// Kept under its key. False: it has no key yet.
bool Remember(int i, bool on) {
    const auto key = g_floatKey.find(i);
    if (key == g_floatKey.end()) return false;
    if (!on && g_floatMemory.Get(key->second).empty()) return true;   // (never set: no line for it)
    if (g_floatMemory.Set(key->second, on ? "on" : "off")) WriteFloats();
    return true;
}

}  // namespace

bool GameFloatOffered(const Screen &s) { return !s.remote && !s.steamDash && s.glueTo < 0; }

void LoadGameFloats() {
    std::FILE *f = std::fopen(FloatsPath().c_str(), "r");
    if (!f) return;
    std::string text;
    char buf[4096];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0 && text.size() < (1 << 20)) text.append(buf, n);
    std::fclose(f);
    g_floatMemory.Load(text);
    std::printf("float in world: %zu remembered (%s)\n", g_floatMemory.Size(), FloatsPath().c_str());
}

void GameFloatKnown(int i, const std::string &key) {
    const auto it = g_screens.find(i);
    if (it == g_screens.end() || !GameFloatOffered(it->second)) return;
    const bool keyed = g_floatKey.count(i) > 0;   // (another app on the panel now: the last one's was its own)
    g_floatKey[i] = key;
    const bool remembered = g_floatMemory.Get(key) == "on";
    if (remembered) g_floatMemory.Used(key);
    else if (!keyed && it->second.gameFloat) return (void)Remember(i, true);   // set before its key came: its key's now
    it->second.gameFloat = remembered;
}

// Its app went: the next one on the panel has its own.
void GameFloatGone(int i) {
    g_floatKey.erase(i);
    const auto it = g_screens.find(i);
    if (it != g_screens.end()) it->second.gameFloat = false;
}

bool SetGameFloat(int i, bool on, const char *by) {
    const auto it = g_screens.find(i);
    if (it == g_screens.end() || !GameFloatOffered(it->second)) return false;
    it->second.gameFloat = on;
    const bool kept = Remember(i, on);
    std::printf("screen %d: float in world %s (%s)%s\n", i + 1, on ? "on: it stays shown in games" : "off", by,
                kept ? "" : "; not remembered: it has no key yet");
    std::fflush(stdout);
    UpdateVisibility();
    return true;
}

}  // namespace ftvr

int ft_vr_game_floats(void) {
    int n = 0;
    for (const auto &[i, s] : ftvr::g_screens) n += s.gameFloat && s.shown && !s.alone;
    return n;
}
