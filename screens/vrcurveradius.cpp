// A panel's curve radius set by hand, kept (user, 2026-11-29: "memorize per display"; the Curve Radius
// slider and Automatic Radius in its bar's menu, vrbarmenu.cpp). A desktop screen's and a remote
// display's are the layout's (`ft-layout curve-radius`, layout/ft_curveradius.py: with its place, and in
// the profiles saved after). An app window's or a game's panel isn't in the layout, so its radius is
// remembered here by its key (TileKnown's: "app:ID"), as its size lock and its bar's edge are, in
// ~/.config/frametop-curveradius.txt, a line each, "KEY<TAB>METRES" (0 once it was automatic again);
// one with no key yet keeps it for the session.
#include "vrpanel.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>

namespace ftvr {
namespace {

dashtiles::Memory g_radiusMemory;         // key -> metres, "0.000" once it was automatic again
std::map<int, std::string> g_radiusKey;   // panel -> its key (TileKnown's)

std::string RadiiPath() {
    const char *home = std::getenv("HOME");
    return std::string(home ? home : "/tmp") + "/.config/frametop-curveradius.txt";
}

// (written when a slider is let go, not while it moves)
void WriteRadii() {
    const std::string path = RadiiPath(), tmp = path + ".tmp";
    std::FILE *f = std::fopen(tmp.c_str(), "w");
    if (!f) return (void)std::fprintf(stderr, "curve radii: can't write %s\n", tmp.c_str());
    const std::string text = g_radiusMemory.Text();
    const bool ok = std::fwrite(text.data(), 1, text.size(), f) == text.size();
    if (std::fclose(f) != 0 || !ok || std::rename(tmp.c_str(), path.c_str()) != 0)
        std::fprintf(stderr, "curve radii: can't write %s\n", path.c_str());
}

// The layout keeps a desktop screen's and a remote display's; the rest are remembered here. Someone's
// panel in a room together (remote.c's "peer:") is a remote screen the layout has no entry for: ft-layout
// would refuse its number, or keep the radius for a disconnected display that has it.
bool Layouts(int i, const Screen &s) {
    const char *app = s.remote ? ft_remote_app(i) : nullptr;
    return !s.floating && !s.gsapp && !(app && !std::strncmp(app, "peer:", 5));
}

std::string Metres(double radius) {
    char m[16];
    std::snprintf(m, sizeof m, "%.3f", radius > 0 ? radius : 0);
    return m;
}

// Its radius kept under its key. False: it has no key yet.
bool Remember(int i, double radius) {
    const auto key = g_radiusKey.find(i);
    if (key == g_radiusKey.end()) return false;
    if (radius <= 0 && g_radiusMemory.Get(key->second).empty()) return true;   // (never set: no line for it)
    if (g_radiusMemory.Set(key->second, Metres(radius))) WriteRadii();
    return true;
}

}  // namespace

void LoadCurveRadii() {
    std::FILE *f = std::fopen(RadiiPath().c_str(), "r");
    if (!f) return;
    std::string text;
    char buf[4096];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0 && text.size() < (1 << 20)) text.append(buf, n);
    std::fclose(f);
    g_radiusMemory.Load(text);
    std::printf("curve radii: %zu remembered (%s)\n", g_radiusMemory.Size(), RadiiPath().c_str());
}

void CurveRadiusKnown(int i, const std::string &key) {
    const auto it = g_screens.find(i);
    if (it == g_screens.end() || Layouts(i, it->second)) return;
    Screen &s = it->second;
    const bool keyed = g_radiusKey.count(i) > 0;   // (another app on the panel now: the last one's radius was its own)
    g_radiusKey[i] = key;
    const double radius = std::atof(g_radiusMemory.Get(key).c_str());
    if (!(radius > 0)) {   // (none, automatic, or a line that isn't a number: "nan" is no radius)
        if (keyed) SetCurveRadius(s, 0);
        else if (s.curveSet > 0) Remember(i, s.curveSet);   // set before its key came: its key's now
        return;
    }
    g_radiusMemory.Used(key);
    SetCurveRadius(s, radius);
    std::printf("screen %d: curve radius %s m (remembered for %s)\n", i + 1, Metres(s.curveSet).c_str(), key.c_str());
}

// Its app went: the next one on the panel has its own, or automatic.
void CurveRadiusGone(int i) {
    if (!g_radiusKey.erase(i)) return;
    const auto it = g_screens.find(i);
    if (it != g_screens.end()) it->second.curveSet = 0;
}

void KeepCurveRadius(int i) {
    const auto it = g_screens.find(i);
    if (it == g_screens.end()) return;
    const Screen &s = it->second;
    const std::string m = Metres(s.curveSet);
    const char *where = "by the layout";
    if (Layouts(i, s)) RunLayout({"curve-radius", std::to_string(i + 1), m});
    else where = Remember(i, s.curveSet) ? "for its app" : "for now: it has no key yet";
    std::printf("screen %d: curve radius %s, kept %s\n", i + 1, s.curveSet > 0 ? (m + " m").c_str() : "automatic", where);
    std::fflush(stdout);
}

}  // namespace ftvr
