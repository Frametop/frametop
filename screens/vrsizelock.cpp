// A panel's size lock (user, 2026-11-29: "an option to disable the window resizing ui (so disabling the
// corner and edge highlights) so they can't be accidentally resized once configured to the desireable
// size"): Lock Size in its bar's menu (panelmenu.h), or `sizelock N on|off`. Locked, nothing resizes it
// by hand: its resize handle is gone (QuietResizeHandle), no corner or edge lights up for a laser or a
// hand (vr.cpp's UpdateCorner, handinput's Panel::fixed), a press there does nothing (StartDrag), two
// hands move and turn it without stretching it, and it comes to the front at the size it has. Its bar
// and its border still move it. What sets a size on purpose still does: Frametop Settings, a profile,
// the `width` and `size` commands.
//   Each panel's lock is remembered by its key (TileKnown's: "screen:2", "app:ID", "remote:HOST/APP")
// in ~/.config/frametop-sizelock.txt, a line each, "KEY<TAB>locked" ("unlocked" once it was unlocked
// again); a panel with no key yet keeps it for the session.
#include "vrpanel.h"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>

namespace ftvr {
namespace {

const char *const kLocked = "locked", *const kUnlocked = "unlocked";
dashtiles::Memory g_lockMemory;         // key -> "locked", or "unlocked" once it was unlocked again
std::map<int, std::string> g_lockKey;   // panel -> its key (TileKnown's)

std::string LocksPath() {
    const char *home = std::getenv("HOME");
    return std::string(home ? home : "/tmp") + "/.config/frametop-sizelock.txt";
}

// (a lock is a rare, deliberate act: written at once)
void WriteLocks() {
    const std::string path = LocksPath(), tmp = path + ".tmp";
    std::FILE *f = std::fopen(tmp.c_str(), "w");
    if (!f) return (void)std::fprintf(stderr, "size locks: can't write %s\n", tmp.c_str());
    const std::string text = g_lockMemory.Text();
    const bool ok = std::fwrite(text.data(), 1, text.size(), f) == text.size();
    if (std::fclose(f) != 0 || !ok || std::rename(tmp.c_str(), path.c_str()) != 0)
        std::fprintf(stderr, "size locks: can't write %s\n", path.c_str());
}

// Its lock kept under its key. False: it has no key yet.
bool Remember(int i, bool on) {
    const auto key = g_lockKey.find(i);
    if (key == g_lockKey.end()) return false;
    if (!on && g_lockMemory.Get(key->second).empty()) return true;   // (never locked: no line for it)
    if (g_lockMemory.Set(key->second, on ? kLocked : kUnlocked)) WriteLocks();
    return true;
}

// Locked or unlocked: a resize going on ends where it is, and its handle goes or comes back.
void Apply(Screen &s, bool on) {
    if (s.sizeLocked == on) return;
    s.sizeLocked = on;
    if (on && s.drag == Drag::Resize) EndDrag(s);
    if (on) return QuietResizeHandle(s), ApplyAlpha(s);
    s.resizePaintedVersion = 0;   // (PaintResizeMask: its hit area again, and the pointer helper told)
    if (s.handle != vr::k_ulOverlayHandleInvalid && s.controlsUp) PinShow(s.handle);
    PlaceChrome(s);
    ApplyAlpha(s);
}

}  // namespace

// A locked panel's resize handle. It comes with the bar (a pooled set is both: chromepool.h), but there
// is nothing to aim at: hidden, so neither SteamVR's lasers nor the pointer helper's ray (it tests the
// overlays that are shown) land on it, with no hit area for ft-screens' own tests and none told to the
// helper again.
void QuietResizeHandle(Screen &s) {
    s.hover[kResizePart] = false, s.cornerGlow = 0;
    s.resizeRegion.clear(), s.resizeRegionMessage.clear();
    s.resizeBuzz.Leave();
    if (s.handle == vr::k_ulOverlayHandleInvalid || s.resizePaintedVersion == kResizeQuiet) return;
    PinHide(s.handle);
    vr::VROverlay()->SetOverlayInputMethod(s.handle, vr::VROverlayInputMethod_None);
    s.resizePaintedVersion = kResizeQuiet;
}

void LoadSizeLocks() {
    std::FILE *f = std::fopen(LocksPath().c_str(), "r");
    if (!f) return;
    std::string text;
    char buf[4096];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0 && text.size() < (1 << 20)) text.append(buf, n);
    std::fclose(f);
    g_lockMemory.Load(text);
    std::printf("size locks: %zu remembered (%s)\n", g_lockMemory.Size(), LocksPath().c_str());
}

void SizeLockKnown(int i, const std::string &key) {
    const bool keyed = g_lockKey.count(i) > 0;   // (another app on the panel now: the last one's lock was its own)
    g_lockKey[i] = key;
    const auto it = g_screens.find(i);
    if (it == g_screens.end()) return;
    Screen &s = it->second;
    if (g_lockMemory.Get(key) != kLocked) {
        if (keyed) Apply(s, false);
        else if (s.sizeLocked) Remember(i, true);   // locked before its key came: its key's now
        return;
    }
    g_lockMemory.Used(key);
    if (!s.sizeLocked) std::printf("screen %d: its size is locked (remembered for %s)\n", i + 1, key.c_str());
    Apply(s, true);
}

// Its app or display went: the next one on the panel isn't locked (unless it's remembered so).
void SizeLockGone(int i) {
    g_lockKey.erase(i);
    const auto it = g_screens.find(i);
    if (it != g_screens.end()) Apply(it->second, false);
}

bool SetSizeLock(int i, bool on, const char *by) {
    const auto it = g_screens.find(i);
    if (it == g_screens.end()) return false;
    const bool kept = Remember(i, on);
    std::printf("screen %d: its size %s (%s)%s\n", i + 1, on ? "locked" : "unlocked", by, kept ? "" : "; not remembered: it has no key yet");
    std::fflush(stdout);
    Apply(it->second, on);
    return true;
}

}  // namespace ftvr
