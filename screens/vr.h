// The OpenVR side of ft-screens (vr.cpp), called from the wlroots compositor (compositor.c).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct ft_dmabuf {
    int width, height;
    uint32_t format;    // DRM_FORMAT_*
    uint64_t modifier;  // DRM_FORMAT_MOD_*
    int n_planes;
    uint32_t offset[4], stride[4];
    int fd[4];
};

// FT_FRONT: a spin (the lazy susan) brought panel `screen` to straight ahead: typing goes there.
enum ft_event_type { FT_MOTION, FT_BUTTON, FT_SCROLL, FT_LEAVE, FT_QUIT, FT_FRONT };

struct ft_event {
    enum ft_event_type type;
    int screen;
    double x, y;      // FT_MOTION: buffer pixels from the top left
    uint32_t button;  // FT_BUTTON: linux BTN_*
    bool pressed;
    bool controller;  // FT_BUTTON: from a hand controller's laser (not the 3D mouse's)
    double dx, dy;    // FT_SCROLL: notches (positive dy: scroll down)
};

bool ft_vr_init(void);
void ft_vr_shutdown(void);
// Modifiers SteamVR can import for a DRM format. Returns the count (at most max).
int ft_vr_modifiers(uint32_t format, uint64_t *out, int max);
// The screens are showing (by the visibility mode; not counting a wrist-pinned screen).
bool ft_vr_screens_shown(void);
// Frametop is paused for a VR game ("pause on"): everything is hidden, and KWin slows down, but for
// the panels that float in the game (gamefloat.h).
bool ft_vr_paused(void);
// ...with no panel shown: nothing needs the display's rate.
bool ft_vr_idle(void);
// How many panels are set to float in games.
int ft_vr_game_floats(void);
// Screen (or floating window) `index` shows now. True without SteamVR (--no-vr).
bool ft_vr_screen_visible(int index);
// How much of a screen you see, for its frame rate (compositor.c): hidden (or out of view),
// in view, or focused (you look at it, or a laser or the mouse is on it). Focused without
// SteamVR (--no-vr) or for an unknown screen.
enum ft_attention { FT_HIDDEN, FT_IN_VIEW, FT_FOCUSED };
enum ft_attention ft_vr_screen_attention(int index);
// The display's refresh rate and the time since its last vsync, in seconds. False without
// them (no SteamVR, or the headset isn't reporting).
bool ft_vr_vsync(double *since, double *hz);
// A panel for screen `index`, width in metres, placed in a row in front of the head.
void ft_vr_screen_create(int index, double metres, int count);
void ft_vr_screen_destroy(int index);
// KWin's scale for a screen (its logical pixels: buffer pixels / scale; the lazy susan sizes by them).
void ft_vr_screen_scale(int index, double scale);
// A key from the input relay (evdev code, 1 press, 0 release, 2 repeat): a press counts as use of the
// front slot's screen, and Ctrl held makes a carry move finely.
void ft_vr_key(uint32_t code, int value);
// Ctrl or Alt pressed while the 3D mouse carries a panel (carry_toggle): true for its press, repeats and
// release, which go to the carry, not the desktop.
bool ft_vr_carry_key(uint32_t code, int value);
// A key for the gamescope app clicked last (vr.cpp's "gamescope apps"; value as ft_vr_key's, a repeat
// sent as a press): true if it went there. A key goes up where it went down; a press doesn't go
// while `elsewhere` (frunner's search has the typing) or while that app's panel is hidden.
bool ft_vr_app_key(uint32_t code, int value, bool elsewhere);
// An app has the typing, on a panel that's shown (the relay grabs the keyboards for it, as for the desktop).
bool ft_vr_app_typing(void);
// ...its panel (-1: none): the gamepad pill goes over it as over a desktop window.
int ft_vr_app_typing_panel(void);
// A click on something that isn't an app (Steam's panels): the typing leaves the apps.
void ft_vr_app_blur(void);
// Where Full Keyboard opens, for the relay's "kbpanel show" (vrkbspot.cpp): "dash" and the bottom
// centre of Steam's page while the dashboard shows it, else "head" and the headset's pose, then
// twelve numbers (a 3x4 pose, rows, the standing universe). False if neither is known.
bool ft_vr_keyboard_spot(char *out, int size);
// The 3D mouse's wheel (notches, + up) during a carry_toggle carry: it pushes the carried panel. False if none.
bool ft_vr_carry_wheel(int notches);
// A remote screen's panel (remote.c): another machine's display, streamed by ft-stream. It
// has a screen's controls and takes the same commands; its frames come through
// ft_vr_screen_present, and its input arrives as events for its index. *restored: it's back
// where it was when its stream last stopped in this run (Remote Displays' Disconnect).
bool ft_vr_remote_create(int index, const char *label, double metres, bool *restored);
// What the remote screen shows (its host and app, each time they're set): its dashboard tile's
// memory key. Another display on the same panel is another key.
void ft_vr_remote_named(int index, const char *host, const char *app);
// A PC app window's scale, as ft-layout says it (remote.c's "remote N scale"); 0: its PC takes none. With
// the size its stream has or will have for it (0 x 0: not said); `answer`: to the scale asked for here.
void ft_vr_remote_scale(int index, double scale, int width, int height, bool answer);
// The wheel over a remote screen (notches, as FT_SCROLL's dy): true if Meta is held and it's a PC app
// window's whose PC takes a scale (vrappscale.cpp): it steps that, and the PC doesn't hear the wheel.
bool ft_vr_app_scale_wheel(int index, double dy);
// Whether the app floating on that panel has Super for itself, with a click or the wheel too (windowdrag.h).
bool ft_vr_app_super(int index);
// A remote screen's host ("192.0.2.61" or with ":PORT") and app ("display:DP-2", "window:0x...",
// "Desktop"), as ft-layout started it (remote.c); NULL for a screen that isn't a remote one.
const char *ft_remote_host(int index);
const char *ft_remote_app(int index);
// App panels can reflow at a new pixel size and keep shortcuts on the headset.
bool ft_remote_free_size(int index);
void ft_remote_resize(int index, int width, int height);
bool ft_remote_local_shortcuts(int index);
// Which one the panel is for the keyboard shortcuts, in the input relay's words (input/app_shortcuts.py):
// "computer CLIENT ADDRESS" for a remote display, "app APP 0|1 LABEL" for an app panel (1: it asked for them, with
// "shortcuts desktop"). False for one that never gets them: a single window of a PC's, someone's panel in
// a room, and an app panel that said "shortcuts local".
#define FT_REMOTE_WHICH 200
bool ft_remote_which(int index, char *out, int size);
// The headset went off for good, or Frametop paused for a VR game (remoteaway.h), and why, as the
// start command's error says it; NULL when that ends. Meanwhile remote.c starts no stream but a
// Together room's (ft-layout starts the others again after). `game`: it's the pause. App panels hear
// "away on [game]" or "away off".
void ft_remote_hold(const char *why, bool game);
// Gamepad mode's pad for remote screen `index` (remote.c): "pad B LT RT LX LY RX RY" or "pad off".
void ft_remote_pad(int index, const char *msg);
// A second ft-screens next to the running desktop (--beside): nothing goes to ft-floatd or
// ft-layout.
void ft_vr_beside(void);
// Quick Access alone, while the Frametop desktop is closed (--quick-only): the palm menu leaves out
// the tiles that need the desktop and offers Open Frametop (palmtiles::WithoutDesktop), and Steam's and
// gamescope's windows stay their own (no GSAPP_PANELS, no STEAM_DASH_PANEL). Before ft_vr_init.
void ft_vr_quick_only(void);
// A spare output's panel, for floating windows (slot numbers from 1): hidden until
// ft-floatd floats a window on it and KWin has the output turned on.
void ft_vr_float_create(int index, int slot);
void ft_vr_float_output(int index, bool on);
// Show a client buffer (identified by `key`) on the screen's panel. False if SteamVR
// can't import it.
bool ft_vr_screen_present(int index, const void *key, const struct ft_dmabuf *buf);
// The panel keeps its picture for now ("hold", while ft-floatd changes its window): new buffers wait.
bool ft_vr_screen_held(int index);
// A buffer is going away: drop its import.
void ft_vr_forget(const void *key);
// Poll panel input and SteamVR events.
void ft_vr_poll(void (*handle)(const struct ft_event *, void *), void *data);
// Gamepad mode's pill (vr.cpp): over the panel typing goes to, `screen` (-1: Steam, no pill), from
// compositor.c's keys_update; and the panel SteamVR's Gamepad mode is for while it's ours (-1: none),
// for the input relay's "pad" (a remote display's).
void ft_vr_gamepad_target(int screen);
int ft_vr_gamepad_screen(void);
// Gamepad mode is on or starting (the VR keyboard stays closed: it would keep SteamVR's laser on), and its end.
bool ft_vr_gamepad_on(void);
void ft_vr_gamepad_leave(const char *why);
// The panel the 3D mouse's laser is on, when its wheel can scroll there directly (the input
// relay's "wheel", not SteamVR's joystick scrolling): it shows, nothing's paused, and nothing
// drags it. -1 when not.
int ft_vr_mouse_screen(void);
// The panel the 3D mouse's laser is on, held press or not (keys_update: Meta to a PC); -1 none.
int ft_vr_mouse_panel(void);
// A position on a panel, before anything is told it: at the locked window's very edge when it's a hair from it (vrmouselock.cpp).
void ft_vr_mouse_edge(int screen, double *x, double *y);
// The pointer went to x, y on a KWin panel, as the seat is about to be told (vrmouselock.cpp: whether KWin's follows).
void ft_vr_mouse_moved(int screen, double x, double y);
// The relay's wheel in the ~100 ms before it hears ft_vr_mouse_screen() went -1 for a held press, a
// torn-off window or a KWin move (keys_update): what SteamVR's scroll would do there (push or pull a
// carried window, tear one off, or scroll under the held button). False if that isn't why it's -1.
bool ft_vr_held_wheel(int notches, void (*handle)(const struct ft_event *, void *), void *data);
// A hand's three-finger scroll, from the hand controller driver or pointer helper (vrhandscroll.cpp).
void ft_vr_hand_scroll(const char *words);
// The grip of the controller that holds a panel, from the input relay: "left|right 1|0" (vrholdturn.cpp).
void ft_vr_hold_grip(const char *words);
// Dictation's notice (vrvoice.cpp): "listen hold|toggle|command LEVEL", "typing" or "off", from ft-voiced.
void ft_vr_voice(const char *words);
// "notice SECONDS TITLE[|DETAIL]" or "notice off": a pill in the wearer's view (vrnotice.cpp). False: not one.
bool ft_vr_notice(const char *words);
// A command from the control socket (@ft_screens); writes the reply (see vrcommand.cpp).
void ft_vr_command(const char *command, char *reply, int reply_size);

#ifdef __cplusplus
}
#endif
