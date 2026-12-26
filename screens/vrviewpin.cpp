// Keep in View for app panels, remembered (viewpin.h): a floating window's or a game's panel pinned to the
// head opens there next time, where and as wide as it was, by its key (TileKnown's), in
// ~/.config/frametop-viewpin.txt, a line each, "KEY<TAB>PLACE" ("off" once it was put anywhere else). A
// desktop screen's and a remote display's pins are the layout's (ft-layout), not here.
//   UpdateViewPins compares each tick instead of every way to pin or move a panel saying so: the menu, a
// carry, a resize, a wrist's ring, the tiles and the control socket all end up in Screen::pinned.
#include "vrpanel.h"
#include "viewpin.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>

namespace ftvr {
namespace {

struct Known {
    std::string key;
    bool waiting = false;    // to open in view, with no head pose yet
    bool inView = false;     // it was, last tick
    Mat rel{};               // ...with this pinRel, this wide, this mode
    double metres = 0;
    levelpin::Mode mode = levelpin::Rigid;
};
std::map<int, Known> g_known;   // panel -> what it shows
dashtiles::Memory g_viewMemory;
dashtiles::SaveTimer g_viewSave;

std::string ViewPinsPath() {
    const char *home = std::getenv("HOME");
    return std::string(home ? home : "/tmp") + "/.config/frametop-viewpin.txt";
}

void WriteViewPins() {
    const std::string path = ViewPinsPath(), tmp = path + ".tmp";
    std::FILE *f = std::fopen(tmp.c_str(), "w");
    if (!f) return (void)std::fprintf(stderr, "keep in view: can't write %s\n", tmp.c_str());
    const std::string text = g_viewMemory.Text();
    const bool ok = std::fwrite(text.data(), 1, text.size(), f) == text.size();
    if (std::fclose(f) != 0 || !ok || std::rename(tmp.c_str(), path.c_str()) != 0)
        std::fprintf(stderr, "keep in view: can't write %s\n", path.c_str());
}

bool OnHead(const Screen &s) { return s.pinned == vr::k_unTrackedDeviceIndex_Hmd; }

// Another panel of the same app is in view, or about to be.
bool AnotherInView(int i, const std::string &key) {
    for (const auto &[j, k] : g_known) {
        const auto it = g_screens.find(j);
        if (j != i && k.key == key && it != g_screens.end() && (k.waiting || OnHead(it->second))) return true;
    }
    return false;
}

void Remember(const std::string &key, const std::string &place) {
    if (g_viewMemory.Set(key, place)) g_viewSave.Changed(NowMs());
}

// The place it has in view now. A walking pin's own offset goes by the room's axes, which say nothing
// about where it is round you next time: the level frame's does.
bool PlaceOf(const Screen &s, viewpin::Place *out) {
    Mat rel = s.pinRel;
    if (s.pinMode == levelpin::Walk) {
        Mat f, p;
        if (!HeadPinFrame(levelpin::Level, &f) || !ScreenPose(s, &p)) return false;
        rel = Mul(Inverse(f), p);
    }
    out->metres = s.metres;
    out->level = s.pinMode != levelpin::Rigid;
    std::memcpy(out->rel, rel.m, sizeof out->rel);
    return true;
}

// Into view where it was. False: no head pose to go by yet.
bool Open(int i, Screen &s, const viewpin::Place &place) {
    Mat rel, f;
    std::memcpy(rel.m, place.rel, sizeof place.rel);
    // (pins follow the head as they did then: that very offset, no head pose needed)
    const bool same = g_pinMode == (place.level ? levelpin::Level : levelpin::Rigid);
    if (!same && !HeadPinFrame(place.level ? levelpin::Level : levelpin::Rigid, &f)) return false;
    TileUnanchor(i, "its app is kept in view");
    // (a game's window opens at a set density; ft-floatd remembers a floating window's own)
    if (s.gsapp && s.width > 0) {
        s.metres = place.metres;
        s.mpp = s.metres / s.width;
        vr::VROverlay()->SetOverlayWidthInMeters(s.overlay, float(s.metres));
        CapCurve(s);
        ApplyCurve(s);
    }
    if (same) PinIn(s, vr::k_unTrackedDeviceIndex_Hmd, rel, g_pinMode);
    else if (!PinAt(s, vr::k_unTrackedDeviceIndex_Hmd, Mul(f, rel))) return false;
    std::printf("screen %d: kept in view, as its app was\n", i + 1);
    std::fflush(stdout);
    return true;
}

}  // namespace

bool ViewPinKept(const Screen &s) { return (s.floating || s.gsapp) && !s.steamDash; }

void LoadViewPins() {
    std::FILE *f = std::fopen(ViewPinsPath().c_str(), "r");
    if (!f) return;
    std::string text;
    char buf[4096];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0 && text.size() < (1 << 20)) text.append(buf, n);
    std::fclose(f);
    g_viewMemory.Load(text);
    std::printf("keep in view: %zu remembered (%s)\n", g_viewMemory.Size(), ViewPinsPath().c_str());
}

bool ViewPinKnown(int i, const std::string &key, bool floated) {
    const auto it = g_screens.find(i);
    if (it == g_screens.end() || !ViewPinKept(it->second)) return false;
    Known k;
    k.key = key;
    viewpin::Place place;
    const bool remembered = viewpin::Parse(g_viewMemory.Get(key), &place);
    if (viewpin::Opens(remembered, floated, AnotherInView(i, key))) {
        g_viewMemory.Used(key);
        k.waiting = !Open(i, it->second, place);
    }
    g_known[i] = k;
    return k.waiting || OnHead(it->second);
}

void ViewPinGone(int i) { g_known.erase(i); }

void UpdateViewPins() {
    for (auto &[i, k] : g_known) {
        const auto it = g_screens.find(i);
        if (it == g_screens.end() || it->second.drag != Drag::None) continue;
        Screen &s = it->second;
        if (k.waiting) {
            viewpin::Place place;
            // (put somewhere else meanwhile: that's where it's wanted)
            k.waiting = s.pinned == kNone && !TileAnchored(i) && viewpin::Parse(g_viewMemory.Get(k.key), &place) && !Open(i, s, place);
            if (k.waiting) continue;
        }
        if (OnHead(s)) {
            if (k.inView && k.mode == s.pinMode && k.metres == s.metres && !std::memcmp(&k.rel, &s.pinRel, sizeof k.rel)) continue;
            viewpin::Place place;
            if (!PlaceOf(s, &place)) continue;   // (no head pose: next tick)
            k.inView = true, k.mode = s.pinMode, k.metres = s.metres, k.rel = s.pinRel;
            Remember(k.key, viewpin::Text(place));
        } else if (k.inView) {
            k.inView = false;
            if (!AnotherInView(i, k.key)) Remember(k.key, "off");
        }
    }
    if (g_viewSave.Due(NowMs())) WriteViewPins();
}

void FlushViewPins() {
    if (g_viewSave.Flush()) WriteViewPins();
}

}  // namespace ftvr
