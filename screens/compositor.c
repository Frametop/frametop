// ft-screens: a minimal Wayland compositor that hosts the nested KWin and shows each of
// its screens as its own SteamVR panel. It replaces gamescope for Frametop:
//   - KWin (nested Wayland backend) opens one window per screen. We send each window its
//     size (xdg_toplevel configure), and KWin resizes that screen to match, so every
//     screen has its own resolution and shape (ultrawide, portrait, 4K...). gamescope
//     never sized its windows and drew them all into one canvas of at most 1920x1080.
//   - KWin renders into DMA-BUFs and hands them to us (linux-dmabuf). We draw nothing:
//     each buffer goes to SteamVR as the panel's texture (vr.cpp, ImportDmabuf).
//     KWin 6.6 puts those pixels on a synchronized subsurface and leaves a 1x1
//     single-pixel buffer on the toplevel. The panel shows the largest DMA-BUF in
//     that tree, and wp_presentation is answered on the toplevel so KWin keeps drawing.
//   - Pointer input from the panels (controller lasers, the 3D mouse) goes to KWin through
//     our seat, as if we were a normal desktop. KWin's nested backend adds our surface
//     coordinates to its output's logical position without undoing its own scale, and its
//     buffers are in pixels, so a panel position in pixels is divided by the screen's KWin
//     scale first ("scale <screen> <s>", from ft-layout).
//
// Usage: ft-screens [--socket NAME] [--control NAME] [--no-vr] [--beside] [--screen WxH@METRES[xSCALE]]...
//                   [--spares N] [--rates F,V,H] [--quick-only] [-- COMMAND ARGS...]
//   --socket    Wayland socket name in $XDG_RUNTIME_DIR (default ft-screens-0)
//   --control   the control socket's abstract name (default ft_screens)
//   --no-vr     run without SteamVR, for tests next to the running desktop: no panels, no
//               input, and nothing sent to the input relay. Commands still work, and
//               "toplevels" shows what KWin opened.
//   --beside    with SteamVR, next to the running desktop, for remote screens (remote.c):
//               nothing goes to the input relay, ft-floatd or ft-layout. Use other --socket
//               and --control names, and no COMMAND.
//   --screen    one per screen, in KWin's order (default: 3440x1440@2.4)
//   --spares    KWin's outputs after the screens: spares for floating windows (ft-floatd
//               turns them on and sizes them; see docs/floating-windows.md)
//   --rates     frame rates in Hz for screens you look at, the rest you see, and hidden ones
//               (0: every display frame; default 0,15,1; see frame_interval)
//   --quick-only  the palm's Quick Access and Steam menu while the Frametop desktop is closed
//               (session/quickaccess.sh): no KWin or COMMAND, its process named ft-quickaccess, and
//               the tiles that need the desktop left out (palmtiles::WithoutDesktop)
//   COMMAND     run with WAYLAND_DISPLAY set to our socket (e.g. the Frametop session)
// Runs in the dev container (wlroots 0.20); KWin connects from the host.
#define _GNU_SOURCE
#include "../conf/ftsock.h"

#include <drm_fourcc.h>
#include <linux/input-event-codes.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/timerfd.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <wayland-server-core.h>
#include <xkbcommon/xkbcommon.h>

#define WLR_USE_UNSTABLE
#include <wlr/interfaces/wlr_keyboard.h>
#include <wlr/render/dmabuf.h>
#include <wlr/render/drm_format_set.h>
#include <wlr/types/wlr_buffer.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_data_device.h>
#include <wlr/types/wlr_fractional_scale_v1.h>
#include <wlr/types/wlr_keyboard.h>
#include <wlr/types/wlr_linux_dmabuf_v1.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_pointer_constraints_v1.h>
#include <wlr/types/wlr_presentation_time.h>
#include <wlr/types/wlr_seat.h>
#include <wlr/types/wlr_shm.h>
#include <wlr/types/wlr_single_pixel_buffer_v1.h>
#include <wlr/types/wlr_subcompositor.h>
#include <wlr/types/wlr_viewporter.h>
#include <wlr/types/wlr_xdg_decoration_v1.h>
#include <wlr/types/wlr_xdg_shell.h>
#include <wlr/util/log.h>
#include <wayland-protocols/presentation-time-enum.h>

#include "vr.h"
#include "screen-scale.h"
#include "controller-click.h"
#include "remote.h"
#include "apppanels.h"
#include "share.h"
#include "../conf/ft_pinlock.h"
#include "logfile.h"
#include "relay-buttons.h"
#include "peerinput.h"
#include "held-keys.h"
#include "waiting-keys.h"
#include "rendernode.h"

#define MAX_SCREENS 24  // screens and spare outputs
// A screen counts as playing a video while its last VIDEO_COMMITS commits each redrew at
// least VIDEO_AREA percent of it, at VIDEO_HZ or more; for VIDEO_HOLD ms after that stops.
#define VIDEO_COMMITS 8
#define VIDEO_AREA 6
#define VIDEO_HZ 10
#define VIDEO_HOLD 1500

struct config {
    int width, height;
    double metres;
};

struct server;

// One KWin window = one screen.
struct screen {
    struct server *server;
    int index;
    struct wlr_xdg_toplevel *toplevel;
    struct wlr_buffer *held;      // on the panel now; unlocked when the next one arrives
    struct wlr_buffer *pending;   // the newest one while the panel is held (ft_vr_screen_held), locked
    struct wlr_buffer *latest;    // this frame's output-layer DMA-BUF, locked until the toplevel commits
    struct wlr_surface *latest_surface;
    int64_t latest_area;
    bool frame_pending;           // a commit waits for its frame callback
    unsigned commits;             // buffers committed, and the last one's size ("toplevels")
    uint64_t present_seq;         // wp_presentation sequence, one per toplevel commit
    int buffer_width, buffer_height;
    bool logical;                 // its last configure was in logical units (kwin_fractional)
    struct wlr_xdg_toplevel_decoration_v1 *decoration;  // answered on the first commit
    struct wl_listener commit, destroy, decoration_destroy, set_title;
    // Its frame rate (see tick): when its last frame callback went (ms), and what its recent
    // commits looked like, to tell a video playing on it.
    uint32_t frame_sent;
    uint32_t commit_ms[VIDEO_COMMITS];
    unsigned commit_at;
    unsigned big;          // a bit per recent commit: it redrew at least VIDEO_AREA percent
    uint32_t video_until;  // counts as a video until then (ms)
};

// Per client buffer: forget its import when it goes away.
struct tracked_buffer {
    struct wlr_buffer *buffer;
    struct wl_listener destroy;
    struct wl_list link;
};

struct server {
    const char *log_path;  // --log: the log file, rotated by size (logfile.h)
    struct wl_display *display;
    struct wl_event_loop *loop;
    struct wlr_seat *seat;
    struct wlr_keyboard keyboard;
    struct ft_lost_keys lost_keys;  // releases that came with no screen focused (held-keys.h)
    struct ft_waiting_keys waiting;  // modifiers held that nothing has down yet (waiting-keys.h)
    struct wlr_xdg_shell *xdg_shell;
    struct wlr_xdg_decoration_manager_v1 *decoration;
    struct wl_listener new_toplevel, new_decoration, new_surface;
    struct screen *screens[MAX_SCREENS];
    struct config config[MAX_SCREENS];
    double scale[MAX_SCREENS];  // KWin's scale for each screen (panel pixels per logical unit)
    int n_config, n_screens;  // n_config: the screens; the outputs after them are spares
    int spares;
    struct wl_list buffers;  // tracked_buffer
    struct wl_event_source *tick;
    int tick_fd;  // timerfd, at absolute times in step with the display's vsync (see schedule)
    int64_t period_ns, base_ns, synced_ns;  // the display's frame time, a tick time, last sync
    double phase_ms;                        // ticks come this long after a vsync
    // Frame rates in Hz for each attention level (0: every display frame), and a remote
    // viewer's lease: until then (ms) every screen gets full rate ("watch").
    int rate[3];
    uint32_t watch_until;
    uint32_t typed_ms;  // the last key sent to the desktop: its screen counts as focused
    struct screen *pointer_focus;
    struct ft_relay_buttons relay_buttons;  // the input relay's mouse buttons held on the seat
    int relay_remote[8];  // ...and those held on a remote screen: its index + 1 (0: none), by BTN_LEFT + n
    struct ft_controller_click controller_click;
    struct ft_peer peer;  // input from the other people of a Together room, on the same seat (peerinput.h)
    pid_t child;
    // Where typing goes: the screens after a click on one, Steam after a click on another
    // panel. The input relay grabs the keyboards while it's the screens (see keys_update).
    bool keys_clicked;    // the last click was on a screen
    bool keys_desktop;    // ...and the screens are showing: typing goes to the desktop
    bool keys_shown;      // the relay was told the screens show (see keys_update)
    bool keys_paused;     // ...and that we're paused ("pause on" from it)
    int keys_floats;      // ...and how many panels float in games (see keys_update)
    int keys_window;      // ...and whether a window of the desktop's is typed in (see keys_update)
    bool keys_wheel;      // ...and that the 3D mouse's wheel comes here (see keys_update)
    int keys_pc;          // ...and whether a PC's desktop has the keys, Meta's too (see keys_update)
    int key_remote;       // the last click was on this remote screen (index): typing goes to it; -1 not
    int mouse_last;       // the panel the 3D mouse was on last, or the one clicked since; -1 none
    int kb_asked;         // the remote screen a click asked the relay to open the keyboard for (-1 none): remote_clicked
    int mouse_on;         // the panel the 3D mouse is on now (-1 none), and since when (ms): keys_follow_mouse
    uint32_t mouse_on_ms;
    bool mouse_parked;    // ...and it hasn't gone to another panel since typing last went to a remote screen,
    int parked_on;        // ...from this one (-1 none) then
    // Frunner's search (frunner/ft-frunner) has the typing while it's open: "frunner on",
    // renewed every second, lapses SPOT_LEASE_MS after the last one (see spot_open).
    uint32_t spot_until;  // ms; 0 closed
    int relay_fd;         // unbound, so the relay can't reply into our control socket
    uint32_t relay_sent;  // when the relay last heard from us (ms)
    unsigned ticks;
    // Full Keyboard (keyboard/, through the relay's "fullkb OPEN", every second while it runs):
    // the "vrkeyboard" commands open and close it (see keyboard_command).
    unsigned kb_close_at;   // ticks: close it then (a text field lost focus), 0 not
    uint32_t fullkb_until;  // ms; it counts as running until then, 0 not
    // The input relay's wheel into KWin's EIS ("kwinei 1" every second while it has one;
    // input/kwin_ei.py): a KWin screen's wheel goes there instead of through the seat until then.
    uint32_t kwinei_until;  // ms; 0 never said
    bool fullkb_open;       // it's up for Frametop
    bool fullkb_auto;       // ...opened for a focused text field
    bool vr;               // connected to SteamVR (not --no-vr)
    bool beside;           // a second instance next to the desktop (--beside): remote screens only
    bool pin_denied;
};

static uint32_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

// ---------------------------------------------------------------- frunner

#define SPOT_LEASE_MS 3000

static bool spot_open(const struct server *s) {
    return s->spot_until && (int32_t)(s->spot_until - now_ms()) > 0;
}

// From the control socket (@ft_screens), so replies come back there; a failing destination is
// logged when it starts failing (ftsock.h).
static void sock_send(struct server *s, struct ft_sock_log *to, const char *msg) {
    ft_sock_send_logged(s->relay_fd, to, msg, strlen(msg), MSG_DONTWAIT);
}

// To ft-frunner's socket (@ft_frunner): "key <code> <value>" while it has the typing, and
// "dismiss <why>" when something else takes it (a click elsewhere, a pause).
static void spot_send(struct server *s, const char *msg) {
    static struct ft_sock_log to = {FT_SOCK_FRUNNER, 0, 0, 0};
    sock_send(s, &to, msg);
}

// To the input relay's control socket (@frametop_relay).
static void relay_send(struct server *s, const char *msg) {
    static struct ft_sock_log to = {FT_SOCK_RELAY, 0, 0, 0};
    sock_send(s, &to, msg);
}

// To ft-floatd (@frametop_float).
static void float_send(struct server *s, const char *msg) {
    static struct ft_sock_log to = {FT_SOCK_FLOAT, 0, 0, 0};
    sock_send(s, &to, msg);
}

static bool kwin_ei(const struct server *s) {
    return s->kwinei_until && (int32_t)(s->kwinei_until - now_ms()) > 0;
}

static bool fullkb(const struct server *s) {
    return s->fullkb_until && (int32_t)(s->fullkb_until - now_ms()) > 0;
}

static void spot_dismiss(struct server *s, const char *why) {
    if (!spot_open(s)) return;
    s->spot_until = 0;
    wlr_log(WLR_INFO, "frunner dismissed (%s)", why);
    char msg[64];
    snprintf(msg, sizeof msg, "dismiss %s", why);
    spot_send(s, msg);
}

// ---------------------------------------------------------------- buffers

static void buffer_destroyed(struct wl_listener *l, void *data) {
    struct tracked_buffer *t = wl_container_of(l, t, destroy);
    ft_vr_forget(t->buffer);
    ft_share_forget(t->buffer);
    wl_list_remove(&t->destroy.link);
    wl_list_remove(&t->link);
    free(t);
}

static void track_buffer(struct server *s, struct wlr_buffer *buffer) {
    struct tracked_buffer *t;
    wl_list_for_each(t, &s->buffers, link) if (t->buffer == buffer) return;
    t = calloc(1, sizeof *t);
    t->buffer = buffer;
    t->destroy.notify = buffer_destroyed;
    wl_signal_add(&buffer->events.destroy, &t->destroy);
    wl_list_insert(&s->buffers, &t->link);
}

// ---------------------------------------------------------------- screens

static bool relay_can_press(struct server *s);
static void release_relay_buttons(struct server *s, const char *why);
static void release_seat_buttons(struct server *s, const char *why);
static void own_hand(struct server *s);
static const char *peer_command(struct server *s, const char *words);
static bool peer_at_host(const struct server *s, int screen);
// Whether a screen (from 0) is a remote one by its number, running or not.
static bool remote_index(int screen) { return screen >= FT_REMOTE_FIRST - 1; }
static void own_hand(struct server *s);

// A video (or anything moving over a large area) on a screen you don't look at keeps the
// full frame rate (see frame_interval): its commits keep redrawing much of it, and keep
// coming as fast as its rate lets them. A cursor blinking or a spinner turning redraws a
// small part, and a page changing now and then doesn't keep coming.
static void note_damage(struct screen *sc, struct wlr_surface *surface, struct wlr_buffer *buffer) {
    int n = 0;
    const pixman_box32_t *r = pixman_region32_rectangles(&surface->buffer_damage, &n);
    int64_t area = 0;
    for (int i = 0; i < n; ++i) area += (int64_t)(r[i].x2 - r[i].x1) * (r[i].y2 - r[i].y1);
    const bool big = area * 100 >= (int64_t)buffer->width * buffer->height * VIDEO_AREA;
    const unsigned all = (1u << VIDEO_COMMITS) - 1;
    sc->big = ((sc->big << 1) | big) & all;
    const uint32_t t = now_ms();
    const uint32_t oldest = sc->commit_ms[sc->commit_at];  // the commit VIDEO_COMMITS ago
    sc->commit_ms[sc->commit_at] = t;
    sc->commit_at = (sc->commit_at + 1) % VIDEO_COMMITS;
    if (sc->big == all && t - oldest <= VIDEO_COMMITS * 1000 / VIDEO_HZ) sc->video_until = t + VIDEO_HOLD;
}

// The screen whose toplevel owns this surface, walking synchronized subsurfaces up.
// KWin 6.6's output layer is one of those children.
static struct screen *screen_for_surface(struct server *s, struct wlr_surface *surface) {
    for (int n = 0; n < 8 && surface; ++n) {
        for (int i = 0; i < MAX_SCREENS; ++i) {
            struct screen *sc = s->screens[i];
            if (sc && sc->toplevel->base->surface == surface) return sc;
        }
        struct wlr_subsurface *sub = wlr_subsurface_try_from_wlr_surface(surface);
        surface = sub ? sub->parent : NULL;
    }
    return NULL;
}

// The largest DMA-BUF of this frame: on the toplevel itself in KWin 6.2, on a
// synchronized child in KWin 6.6, whose toplevel has a 1x1 single-pixel buffer.
// wlroots drops a synchronized child's current buffer again before the parent's commit
// signal, so the layer's DMA-BUF is only visible in the child's own commit. Keep it.
static void note_layer_buffer(struct screen *sc, struct wlr_surface *surface) {
    struct wlr_buffer *buffer = surface->current.buffer;
    struct wlr_dmabuf_attributes attrs;
    if (!buffer || !wlr_buffer_get_dmabuf(buffer, &attrs)) return;
    const int64_t area = (int64_t)buffer->width * buffer->height;
    if (area < sc->latest_area) return;
    if (sc->latest == buffer) {
        sc->latest_surface = surface;
        sc->latest_area = area;
        return;
    }
    if (sc->latest) wlr_buffer_unlock(sc->latest);
    sc->latest = wlr_buffer_lock(buffer);
    sc->latest_surface = surface;
    sc->latest_area = area;
}

// wlroots looks up a wl_output on this output's resource list before it sends
// presented. An empty list skips that and still sends presented. KWin waits for it,
// on the toplevel, including when the pixels came from a child.
static void send_presented(struct wlr_surface *surface, uint32_t refresh, uint64_t seq) {
    struct wlr_presentation_feedback *feedback = wlr_presentation_surface_sampled(surface);
    if (!feedback) return;
    static struct wlr_output output;
    static bool ready;
    if (!ready) {
        wl_list_init(&output.resources);
        ready = true;
    }
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    const struct wlr_presentation_event event = {
        .output = &output,
        .tv_sec = (uint64_t)ts.tv_sec,
        .tv_nsec = (uint32_t)ts.tv_nsec,
        .refresh = refresh,
        .seq = seq,
        .flags = WP_PRESENTATION_FEEDBACK_KIND_VSYNC,
    };
    wlr_presentation_feedback_send_presented(feedback, &event);
    wlr_presentation_feedback_destroy(feedback);
}

static void present(struct screen *sc, struct wlr_buffer *buffer);

static void drop_pending(struct screen *sc) {
    if (sc->pending) wlr_buffer_unlock(sc->pending);
    sc->pending = NULL;
}

static enum wl_iterator_result find_fractional(struct wl_resource *r, void *found) {
    if (strcmp(wl_resource_get_class(r), "wp_fractional_scale_v1") != 0) return WL_ITERATOR_CONTINUE;
    *(bool *)found = true;
    return WL_ITERATOR_STOP;
}

// KWin 6.6 takes a nested output's scale from wp_fractional_scale_v1 (preferred_scale) and makes
// the output its configure size times that scale, so a screen's configure size is its pixels over
// its scale there. KWin 6.2 makes no wp_fractional_scale_v1 object: it keeps the pixels of the
// first configure and the scale kscreen-doctor sets, and makes any later configure that size
// times its scale, so its screens are configured in pixels, once, as before.
static bool kwin_fractional(struct screen *sc) {
    bool found = false;
    wl_client_for_each_resource(wl_resource_get_client(sc->toplevel->base->resource), find_fractional, &found);
    return found;
}

// A configured screen's size to KWin: its pixels, or (kwin_fractional) its logical size after
// its preferred scale.
static void configure_screen(struct screen *sc) {
    struct server *s = sc->server;
    const double scale = s->scale[sc->index];
    struct wlr_xdg_surface *xdg = sc->toplevel->base;
    wlr_fractional_scale_v1_notify_scale(xdg->surface, scale);
    // a size wants an initialized surface, or its first commit (screen_commit)
    if (sc->index >= s->n_config || !(xdg->initialized || xdg->initial_commit)) return;
    const struct config *c = &s->config[sc->index];
    sc->logical = kwin_fractional(sc);
    if (sc->logical)
        wlr_xdg_toplevel_set_size(sc->toplevel, ft_screen_toplevel_dim(c->width, scale),
                                  ft_screen_toplevel_dim(c->height, scale));
    else
        wlr_xdg_toplevel_set_size(sc->toplevel, c->width, c->height);
}

static void screen_commit(struct wl_listener *l, void *data) {
    struct screen *sc = wl_container_of(l, sc, commit);
    struct wlr_xdg_surface *xdg = sc->toplevel->base;
    if (xdg->initial_commit) {
        // First commit: tell KWin the size of this screen, after its preferred scale (KWin 6.6
        // resizes from both: configure_screen). A spare is FT_SPARE_WIDTH x FT_SPARE_HEIGHT until
        // ft-floatd sizes it.
        if (sc->index < sc->server->n_config) {
            configure_screen(sc);
        } else {
            wlr_fractional_scale_v1_notify_scale(xdg->surface, sc->server->scale[sc->index]);
            wlr_xdg_toplevel_set_size(sc->toplevel, FT_SPARE_WIDTH, FT_SPARE_HEIGHT);
        }
        wlr_xdg_toplevel_set_activated(sc->toplevel, true);
        if (sc->decoration)
            wlr_xdg_toplevel_decoration_v1_set_mode(sc->decoration, WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
        return;
    }
    note_layer_buffer(sc, xdg->surface);  // KWin 6.2 draws on the toplevel
    struct wlr_buffer *buffer = sc->latest;
    struct wlr_surface *content = sc->latest_surface ? sc->latest_surface : xdg->surface;
    sc->latest = NULL;
    sc->latest_surface = NULL;
    sc->latest_area = -1;
    // Frame callbacks and presentation feedback are on the toplevel. KWin stops
    // after two frames if either goes unanswered, even before the layer has a buffer.
    sc->frame_pending = true;
    send_presented(xdg->surface, (uint32_t)sc->server->period_ns, ++sc->present_seq);
    if (!buffer) {
        if (sc->present_seq == 40 && sc->commits == 0)
            wlr_log(WLR_ERROR, "screen %d: no DMA-BUF in 40 commits (shm, or a surface we don't look at); "
                    "nothing was presented", sc->index + 1);
        return;
    }
    static int logged;
    if (logged < 4) {
        ++logged;
        wlr_log(WLR_INFO, "screen %d: %s %dx%d", sc->index + 1,
                content == xdg->surface ? "buffer" : "output layer", buffer->width, buffer->height);
    }
    ++sc->commits;
    note_damage(sc, content, buffer);
    sc->buffer_width = buffer->width, sc->buffer_height = buffer->height;
    if (buffer == sc->held) {
        wlr_buffer_unlock(buffer); // the lock taken when this frame's layer committed
        drop_pending(sc);          // (older than this)
        return;
    }
    if (ft_vr_screen_held(sc->index)) {
        // ft-floatd is changing this window: the panel keeps the picture it has, and the newest
        // buffer waits (with this frame's lock) for the tick that ends the hold.
        if (sc->pending) wlr_buffer_unlock(sc->pending);
        sc->pending = buffer;
        return;
    }
    drop_pending(sc);  // a hold that ended since the last tick: this one is newer
    present(sc, buffer);
}

// A buffer's DMA-BUF, as vr.h and share.h take it (its fds stay the buffer's).
static bool describe(void *buffer, struct ft_dmabuf *b) {
    struct wlr_dmabuf_attributes a;
    if (!wlr_buffer_get_dmabuf(buffer, &a)) return false;
    *b = (struct ft_dmabuf){.width = a.width, .height = a.height, .format = a.format, .modifier = a.modifier,
                            .n_planes = a.n_planes};
    for (int i = 0; i < a.n_planes && i < 4; ++i) {
        b->offset[i] = a.offset[i];
        b->stride[i] = a.stride[i];
        b->fd[i] = a.fd[i];
    }
    return true;
}

// The share tap's (share.h) look at the buffers: what is on a desktop screen's panel. Not a
// spare output's: a floating window's picture is a part of its buffer.
static void *shared_buffer(void *data, int index) {
    const struct server *s = data;
    return index >= 0 && index < s->n_config && s->screens[index] ? s->screens[index]->held : NULL;
}
static void keep_buffer(void *buffer) { wlr_buffer_lock(buffer); }
static void release_buffer(void *buffer) { wlr_buffer_unlock(buffer); }
static const struct ft_share_buffers share_buffers = {shared_buffer, describe, keep_buffer, release_buffer};

// Put a buffer (locked once, for us to let go of) on the screen's panel.
static void present(struct screen *sc, struct wlr_buffer *buffer) {
    struct ft_dmabuf b;
    if (!describe(buffer, &b)) {
        wlr_buffer_unlock(buffer);
        return;
    }
    track_buffer(sc->server, buffer);
    if (!ft_vr_screen_present(sc->index, buffer, &b)) {
        wlr_buffer_unlock(buffer);
        return;
    }
    // Keep this buffer until the next frame replaces it, so SteamVR never samples a
    // buffer KWin is drawing into; then let KWin have the previous one back.
    // `buffer` is already locked for this frame. One more lock is the one `held` keeps.
    wlr_buffer_lock(buffer);
    if (sc->held) wlr_buffer_unlock(sc->held);
    sc->held = buffer;
    wlr_buffer_unlock(buffer);
    ft_share_presented(sc->index);
}

static void keyboard_enter(struct server *s, struct wlr_surface *surface);
static void release_keys(struct server *s, const char *why);

static void screen_destroy(struct wl_listener *l, void *data) {
    struct screen *sc = wl_container_of(l, sc, destroy);
    struct server *s = sc->server;
    wlr_log(WLR_INFO, "screen %d closed", sc->index + 1);
    if (sc->held) wlr_buffer_unlock(sc->held);
    drop_pending(sc);
    if (sc->latest) wlr_buffer_unlock(sc->latest);
    ft_vr_screen_destroy(sc->index);
    if (s->seat->keyboard_state.focused_surface == sc->toplevel->base->surface) {
        // Typing had this screen. wlroots would leave no screen focused, and drop the release
        // of a key held meanwhile, so KWin kept it down (Meta, and every click moved
        // a window). Focus goes to a screen that's left, and the held keys come up there (or
        // with the next focus, if none is left).
        bool alive[MAX_SCREENS];
        for (int i = 0; i < MAX_SCREENS; ++i) alive[i] = s->screens[i] != NULL;
        const int to = ft_focus_survivor(alive, MAX_SCREENS, sc->index,
                                         s->pointer_focus ? s->pointer_focus->index : -1, s->n_config);
        if (to >= 0) {
            keyboard_enter(s, s->screens[to]->toplevel->base->surface);
            wlr_log(WLR_INFO, "typing goes to screen %d", to + 1);
        } else {
            wlr_seat_keyboard_notify_clear_focus(s->seat);
        }
        release_keys(s, "its screen closed");
    }
    if (sc->server->pointer_focus == sc) {
        release_relay_buttons(sc->server, "its screen closed");
        sc->server->pointer_focus = NULL;
    }
    if (sc->decoration) wl_list_remove(&sc->decoration_destroy.link);
    sc->server->screens[sc->index] = NULL;
    wl_list_remove(&sc->commit.link);
    wl_list_remove(&sc->destroy.link);
    wl_list_remove(&sc->set_title.link);
    free(sc);
}

// KWin titles each window "KDE Wayland Compositor <output name>", with "- Output disabled"
// after it while that output is off.
static void screen_title(struct wl_listener *l, void *data) {
    struct screen *sc = wl_container_of(l, sc, set_title);
    const char *title = sc->toplevel->title ? sc->toplevel->title : "";
    wlr_log(WLR_INFO, "screen %d: \"%s\"", sc->index + 1, title);
    if (sc->index >= sc->server->n_config) ft_vr_float_output(sc->index, !strstr(title, "Output disabled"));
}

static void new_toplevel(struct wl_listener *l, void *data) {
    struct server *s = wl_container_of(l, s, new_toplevel);
    struct wlr_xdg_toplevel *toplevel = data;
    int index = 0;
    while (index < MAX_SCREENS && s->screens[index]) ++index;
    if (index == MAX_SCREENS) {
        wlr_log(WLR_ERROR, "more than %d screens; ignoring one", MAX_SCREENS);
        return;
    }
    struct screen *sc = calloc(1, sizeof *sc);
    sc->server = s;
    sc->index = index;
    sc->toplevel = toplevel;
    sc->latest_area = -1;
    s->screens[index] = sc;
    if (index >= s->n_config) {
        wlr_log(WLR_INFO, "screen %d: KWin window, a spare output (floating window %d)", index + 1,
                index - s->n_config + 1);
        ft_vr_float_create(index, index - s->n_config + 1);
    } else {
        const struct config *c = &s->config[index];
        wlr_log(WLR_INFO, "screen %d: KWin window, %dx%d, %.2f m wide", index + 1, c->width, c->height, c->metres);
        ft_vr_screen_create(index, c->metres, s->n_config);
    }
    sc->commit.notify = screen_commit;
    wl_signal_add(&toplevel->base->surface->events.commit, &sc->commit);
    sc->destroy.notify = screen_destroy;
    wl_signal_add(&toplevel->events.destroy, &sc->destroy);
    sc->set_title.notify = screen_title;
    wl_signal_add(&toplevel->events.set_title, &sc->set_title);
}

// KWin asks for server-side decorations for its screens; we draw none. It asks before its
// first commit, when a configure isn't allowed yet, so the answer waits for that commit.
static void decoration_destroyed(struct wl_listener *l, void *data) {
    struct screen *sc = wl_container_of(l, sc, decoration_destroy);
    wl_list_remove(&sc->decoration_destroy.link);
    sc->decoration = NULL;
}

static void new_decoration(struct wl_listener *l, void *data) {
    struct server *s = wl_container_of(l, s, new_decoration);
    struct wlr_xdg_toplevel_decoration_v1 *d = data;
    for (int i = 0; i < MAX_SCREENS; ++i) {
        struct screen *sc = s->screens[i];
        if (!sc || sc->toplevel != d->toplevel) continue;
        sc->decoration = d;
        sc->decoration_destroy.notify = decoration_destroyed;
        wl_signal_add(&d->events.destroy, &sc->decoration_destroy);
        if (d->toplevel->base->initialized)
            wlr_xdg_toplevel_decoration_v1_set_mode(d, WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
    }
}

// ---------------------------------------------------------------- input from the panels

// Typing goes to remote screen `index` (or to the desktop: -1). The one it leaves lets go of
// the keys it held; the one it goes to hears "focus" (the shared clipboard).
static void remote_clicked(struct server *s, int index);
static void set_key_remote(struct server *s, int index) {
    if (s->key_remote >= 0 && s->key_remote != index) ft_remote_blur(s->key_remote);
    if (index != s->kb_asked) s->kb_asked = -1;
    s->key_remote = index;
    if (index >= 0) ft_remote_focus(index), s->mouse_last = index, s->mouse_parked = true, s->parked_on = ft_vr_mouse_panel();
}

// A pointer event on one of the desktop's screens or floating windows, to the seat: the
// wearer's (handle_vr_event), or someone else's in a Together room (peer_pointer).
static void seat_event(struct server *s, const struct ft_event *e) {
    struct screen *sc = s->screens[e->screen];
    struct wlr_surface *surface = sc->toplevel->base->surface;
    const uint32_t t = now_ms();
    const double x = e->x / s->scale[e->screen], y = e->y / s->scale[e->screen];  // KWin's units
    switch (e->type) {
        case FT_MOTION:
        case FT_BUTTON:
            if (s->pointer_focus != sc) {
                // KWin's nested backend ignores the position in wl_pointer.enter, and wlroots
                // drops a motion to the position it entered at, so KWin would keep its old
                // pointer until the next move: a press right after crossing onto another
                // screen landed where the pointer had been. Entering one unit off makes the
                // motion below go through.
                // With a button held (a window or a drag carried onto another screen), enter
                // without wlroots' notify_enter: on a new surface it forgets the held buttons
                // (reset_buttons), so their release was dropped and KWin kept the window moving
                // until the next click. KWin is one client with a surface per screen, so the
                // release belongs on the new one.
                if (s->seat->pointer_state.button_count && !wlr_seat_pointer_has_grab(s->seat))
                    wlr_seat_pointer_enter(s->seat, surface, x + 1, y);
                else
                    wlr_seat_pointer_notify_enter(s->seat, surface, x + 1, y);
                s->pointer_focus = sc;
            }
            wlr_seat_pointer_notify_motion(s->seat, t, x, y);
            if (e->type == FT_BUTTON) {
                // Keyboard focus first: releases owed to KWin (keyboard_enter) arrive before the
                // press, so a Meta that was stuck doesn't make it a window move.
                if (e->pressed) keyboard_enter(s, surface);
                wlr_seat_pointer_notify_button(s->seat, t, e->button,
                                               e->pressed ? WL_POINTER_BUTTON_STATE_PRESSED
                                                          : WL_POINTER_BUTTON_STATE_RELEASED);
            }
            break;
        case FT_SCROLL:
            if (s->pointer_focus != sc) break;
            if (sc->index >= s->n_config && e->dy != 0 &&
                (wlr_keyboard_get_modifiers(&s->keyboard) & WLR_MODIFIER_LOGO)) {
                if (!ft_vr_app_super(sc->index)) {
                    // Meta+scroll on a floating window: its scale, bigger or smaller (ft-floatd).
                    char msg[48];
                    snprintf(msg, sizeof msg, "scale %d %d", sc->index + 1, e->dy < 0 ? 1 : -1);
                    float_send(s, msg);
                    break;
                }
                // Its app's own Meta+scroll. The relay sees no laser's wheel: Meta wasn't tapped.
                relay_send(s, "notap");
            }
            if (kwin_ei(s)) {
                // KWin's nested backend passes a seat's wheel on without its steps or source, and
                // an app that reads a wheel only from its steps (Zed) never scrolls: KWin's EIS
                // passes the steps on (issue 108). The motion above has put KWin's pointer here.
                char msg[48];
                snprintf(msg, sizeof msg, "kwinscroll %d %d", (int)lround(e->dx * 120), (int)lround(e->dy * 120));
                relay_send(s, msg);
                break;
            }
            if (e->dy != 0)
                wlr_seat_pointer_notify_axis(s->seat, t, WL_POINTER_AXIS_VERTICAL_SCROLL, e->dy * 15,
                                             (int32_t)(e->dy * 120), WL_POINTER_AXIS_SOURCE_WHEEL,
                                             WL_POINTER_AXIS_RELATIVE_DIRECTION_IDENTICAL);
            if (e->dx != 0)
                wlr_seat_pointer_notify_axis(s->seat, t, WL_POINTER_AXIS_HORIZONTAL_SCROLL, e->dx * 15,
                                             (int32_t)(e->dx * 120), WL_POINTER_AXIS_SOURCE_WHEEL,
                                             WL_POINTER_AXIS_RELATIVE_DIRECTION_IDENTICAL);
            break;
        case FT_LEAVE:
            if (s->pointer_focus == sc) {
                release_relay_buttons(s, "the pointer left the screens");
                // Any other button still held (the 3D mouse's or a laser's press) is released
                // here too: clearing the focus forgets it, its release would be dropped, and
                // KWin would keep a move or drag going until the next click.
                release_seat_buttons(s, "the pointer left the screens");
                wlr_seat_pointer_notify_clear_focus(s->seat);
                s->pointer_focus = NULL;
            }
            break;
        default:
            break;
    }
    wlr_seat_pointer_notify_frame(s->seat);
}

static void send_key(struct server *s, uint32_t code, int pressed);

// A click or a wheel on its way to a panel takes the modifiers that wait with it
// (waiting-keys.h): down first on remote screen `remote`, or on the desktop (-1), so it's the
// Meta+click or Meta+wheel it was pressed as. Their releases come from the relay like any key's.
static void waiting_keys_go(struct server *s, int remote) {
    uint32_t code;
    while ((code = ft_waiting_keys_take(&s->waiting))) {
        if (remote >= 0) ft_remote_key(remote, code, true);
        else send_key(s, code, 1);
        wlr_log(WLR_INFO, "key %u, held for its combination: down on %s with a click or the wheel", code,
                remote >= 0 ? "the remote screen" : "the desktop");
    }
}

static bool panel_there(const struct server *s, int screen) {
    return ft_remote_is(screen) || (screen >= 0 && screen < MAX_SCREENS && s->screens[screen]);
}

// Holds a controller's click still (controller-click.h), before the event goes to its side, as a
// release may belong on the other one. False: the event goes nowhere.
static bool steady_click(struct server *s, struct ft_event *e) {
    struct ft_controller_click *c = &s->controller_click;
    // A pressed panel that's gone (a window its own press closed) ends the hold, and a release for
    // it only counts as one. A drag that went on to another panel lives as long as that one.
    if (c->held && !panel_there(s, c->dragging ? c->at : c->screen)) c->held = c->dragging = false;
    if (!panel_there(s, e->screen)) {
        ft_controller_click_buttons(c, e);
        return true;
    }
    return ft_controller_click_event(c, e, remote_index(e->screen) ? 1 : s->scale[e->screen], FT_REMOTE_FIRST - 1);
}

static void handle_vr_event(const struct ft_event *e, void *data) {
    if (e->type != FT_QUIT && !ft_pin_allowed()) return;
    struct server *s = data;
    if (e->type == FT_QUIT) {
        wl_display_terminate(s->display);
        return;
    }
    // The relay's Frametop keyboard goes by what pressed last (input/last_press.py).
    if (e->type == FT_BUTTON && e->pressed && !s->beside) relay_send(s, "panelpress");
    struct ft_event steady = *e;
    if (!steady_click(s, &steady)) return;
    if (s->vr && (e->type == FT_MOTION || (e->type == FT_BUTTON && e->x >= 0))) ft_vr_mouse_edge(e->screen, &steady.x, &steady.y);
    e = &steady;
    if (ft_remote_is(e->screen)) {
        // Another machine's display: its stream takes the input, and a click or a spin to it
        // takes the typing there too. That machine has one pointer as well, and someone of a
        // Together room may be at it through a window of it they were given: the same turns
        // as on the desktop, below. What the wearer holds there is the wearer's alone, so
        // anything of theirs with a button down is their hand.
        if (peer_at_host(s, e->screen)) {
            if (ft_remote_held() || ft_peer_hand(&s->peer, e, false)) own_hand(s);
            else if (ft_peer_holds(&s->peer, now_ms())) return;
        }
        if (e->type == FT_BUTTON && e->pressed) spot_dismiss(s, "click");
        if ((e->type == FT_BUTTON && e->pressed) || e->type == FT_FRONT) {
            set_key_remote(s, e->screen);
            s->keys_clicked = true;
        }
        if (e->type == FT_BUTTON && e->pressed && e->button == BTN_LEFT) remote_clicked(s, e->screen);   // (as relay_button)
        if (e->type == FT_SCROLL && ft_vr_app_scale_wheel(e->screen, e->dy)) return;
        // (a wheel only where the typing is: the releases go where typing goes)
        if ((e->type == FT_BUTTON && e->pressed) || (e->type == FT_SCROLL && s->key_remote == e->screen))
            waiting_keys_go(s, e->screen);
        ft_remote_event(e);
        return;
    }
    if (e->screen < 0 || e->screen >= MAX_SCREENS || !s->screens[e->screen]) return;
    if (e->type == FT_MOTION || e->type == FT_BUTTON || e->type == FT_SCROLL) ft_remote_pointer_away();
    // The pointer and the keyboard are one seat's, and in a Together room someone else may be
    // at them (peerinput.h): the wearer's hand takes them back, and their pointer only resting
    // on a screen moves nothing meanwhile.
    if (ft_peer_hand(&s->peer, e, s->seat->pointer_state.button_count > 0)) own_hand(s);
    else if (ft_peer_holds(&s->peer, now_ms())) return;
    if (e->type == FT_FRONT) {
        // A spin brought this panel to the front: typing goes to it, as after a click there,
        // and ft-floatd makes its window (or the top one on a screen) KWin's active window.
        keyboard_enter(s, s->screens[e->screen]->toplevel->base->surface);
        s->keys_clicked = true;
        set_key_remote(s, -1);
        if (s->beside) return;
        char msg[32];
        snprintf(msg, sizeof msg, "front %d", e->screen + 1);
        float_send(s, msg);
        return;
    }
    if ((e->type == FT_BUTTON && e->pressed) || e->type == FT_SCROLL) waiting_keys_go(s, -1);
    if (e->type == FT_MOTION && s->vr) ft_vr_mouse_moved(e->screen, e->x, e->y);
    seat_event(s, e);
    if (e->type == FT_BUTTON && e->pressed) {  // the wearer's click: typing goes to this screen
        spot_dismiss(s, "click");
        s->keys_clicked = true;
        set_key_remote(s, -1);
    }
}

// How long the 3D mouse rests on another panel before typing leaves a remote screen for it (ms):
// a sweep across one on the way to another spot of the PC's doesn't take it.
#define KEYS_FOLLOW_MS 400

// A click on remote screen `index`. Its host never says when a text field there takes focus, so the
// click stands in for one (user, 2026-11-21: the keyboard set to open for text fields didn't open
// on the PCs' screens): the relay opens Full Keyboard as for a desktop text field, by the Keyboard
// setting. Once per remote screen while typing stays on it, so closing the keyboard there sticks
// until typing goes somewhere else.
static void remote_clicked(struct server *s, int index) {
    if (s->kb_asked == index) return;
    s->kb_asked = index;
    relay_send(s, "remoteclick");
}

// Typing goes to panel `screen`, as after a laser's click there: a remote screen's stream, or the
// desktop with KWin's keyboard on that screen.
static void typing_to(struct server *s, int screen) {
    if (ft_remote_is(screen)) {
        set_key_remote(s, screen);
    } else {
        if (screen >= 0 && screen < MAX_SCREENS && s->screens[screen] && s->screens[screen]->toplevel)
            keyboard_enter(s, s->screens[screen]->toplevel->base->surface);
        set_key_remote(s, -1);
    }
    s->keys_clicked = true;
}

// The 3D mouse left the remote screen typing went to and rests on another panel (user, 2026-11-21:
// "it's only typing into the vibepollo display and is not typing into others when I change the
// cursor focus"): typing comes with it, to that panel, another remote screen or one of the
// desktop's, as Meta does (keys_update's sixth word). A press held (a drag off the PC's screen)
// moves nothing, and nor does a 3D mouse left where it was while a hand's tap or a controller's
// click took typing to the remote screen (off every panel meanwhile too: Full Keyboard opening over it).
static void keys_follow_mouse(struct server *s, int mouse, uint32_t t) {
    if (mouse != s->mouse_on) s->mouse_on = mouse, s->mouse_on_ms = t;
    if (mouse >= 0 && mouse != s->parked_on) s->mouse_parked = false;
    if (s->key_remote < 0 || mouse < 0 || mouse == s->key_remote || s->mouse_parked) return;
    if (t - s->mouse_on_ms < KEYS_FOLLOW_MS || ft_vr_mouse_screen() != mouse) return;
    wlr_log(WLR_INFO, "typing leaves remote %d: the 3D mouse is on panel %d", s->key_remote, mouse);
    typing_to(s, mouse);
}

// Tell the input relay where typing goes, and whether the screens show, on a change and every
// second: while it's the desktop, the relay grabs pass-through keyboards so SteamVR (and the
// Steam app with gamescope's focus) doesn't get the keys too. Without word from us for a few
// seconds, the relay gives the keyboards back, so a closed desktop doesn't keep them. Full
// Keyboard hears both from the relay: it shows over the screens and types into the desktop.
static void keys_update(struct server *s) {
    if (!s->vr || s->beside) return;  // a test instance leaves the running desktop's keyboards alone
    if (s->spot_until && ft_vr_paused()) spot_dismiss(s, "paused");
    if (s->spot_until && !spot_open(s)) {
        s->spot_until = 0;
        wlr_log(WLR_INFO, "frunner's lease lapsed");
    }
    keys_follow_mouse(s, ft_vr_mouse_panel(), now_ms());
    // Frunner's search takes typing from wherever it went, Steam too.
    const bool shown = ft_vr_screens_shown();
    // Only while something takes the keys: a remote screen that's still there, or a KWin window
    // with the focus. Without one (the remote screen clicked last disconnected, with no KWin at
    // all when streaming without the desktop) a grabbed keyboard would type nowhere.
    const bool target = (s->key_remote >= 0 && ft_remote_is(s->key_remote)) || s->seat->keyboard_state.focused_surface;
    const bool desktop = spot_open(s) || ft_vr_app_typing() || (s->keys_clicked && shown && target);
    // Gamepad mode's pill goes over the panel typing goes to: a gamescope app's, the remote screen, or
    // the one KWin has keyboard focus on (vr.cpp, "the gamepad pill").
    int pill = spot_open(s) ? -1 : ft_vr_app_typing_panel();
    if (desktop && !spot_open(s) && pill < 0) {
        if (s->key_remote >= 0 && ft_remote_is(s->key_remote)) pill = s->key_remote;
        for (int i = 0; i < MAX_SCREENS && pill < 0; ++i)
            if (s->screens[i] && s->screens[i]->toplevel &&
                s->screens[i]->toplevel->base->surface == s->seat->keyboard_state.focused_surface)
                pill = i;
    }
    ft_vr_gamepad_target(pill);
    // The fourth word is our pause: a "pause on|off" from the relay that never came (its socket
    // was full) leaves us out of step until it hears this and says it again.
    const bool paused = ft_vr_paused();
    const uint32_t t = now_ms();
    // The fifth word: the 3D mouse's laser is on a panel, so its wheel comes here ("wheel").
    const bool wheel = ft_vr_mouse_screen() >= 0;
    // The sixth: a remote screen has the typing, with the 3D mouse on it (1), or on no panel since
    // it was (2: the relay takes that for the PC's while the 3D mouse sleeps). Then the key
    // combinations in the rules' "remote_key_bindings" are the PC's (Super+Space opens its
    // launcher, not frunner; the gaze clicks stay ours): input-relay.py's pc_keys. The 3D mouse on
    // another panel, or awake off every panel, gives them back (3: the PC still gets what's
    // typed, but no Meta combination). Whichever it is, a Meta combination the rules don't give
    // the PC never goes there: the relay sends those keys "here" (handle_key).
    const int mouse = ft_vr_mouse_panel();
    if (mouse >= 0) s->mouse_last = mouse;
    const bool remote = desktop && !spot_open(s) && !ft_vr_app_typing() && s->key_remote >= 0 &&
                        ft_remote_is(s->key_remote);
    // (a 3D mouse parked on another panel while a hand's tap took typing there counts as on it: the
    // letters go to the PC, so Meta does too)
    // Keep the remote typing target (3) so Meta waits for its chord. Ordinary
    // keys still reach the app, but the relay resolves shortcuts on the Frame.
    const int pc = !remote ? 0 : ft_remote_local_shortcuts(s->key_remote) ? 3
                 : mouse == s->key_remote || (s->mouse_parked && mouse >= 0) ? 1
                 : mouse < 0 && (s->mouse_last == s->key_remote || s->mouse_parked) ? 2 : 3;
    // The seventh: how many panels float in games, for which the relay hides the desktop for a game
    // where it would close it (game_pause.py).
    const int floats = ft_vr_game_floats();
    // The eighth: a window of the desktop's is typed in (1), frunner's search over it (2), or neither (0: a
    // remote screen, a gamescope app, Steam). An app's own Super shortcuts and the close key go by it.
    const int window = !desktop ? 0 : spot_open(s) ? 2 : remote || ft_vr_app_typing() ? 0 : 1;
    if (desktop == s->keys_desktop && shown == s->keys_shown && paused == s->keys_paused && wheel == s->keys_wheel && floats == s->keys_floats &&
        window == s->keys_window && pc == s->keys_pc && t - s->relay_sent < 1000)
        return;
    if (desktop != s->keys_desktop) wlr_log(WLR_INFO, "typing goes to %s", desktop ? "the desktop" : "Steam");
    s->keys_desktop = desktop;
    s->keys_shown = shown;
    s->keys_paused = paused;
    s->keys_wheel = wheel;
    s->keys_floats = floats;
    s->keys_window = window;
    if ((pc == 1 || pc == 2) != (s->keys_pc == 1 || s->keys_pc == 2))
        wlr_log(WLR_INFO, "Meta goes to %s", pc == 1 || pc == 2 ? "the PC" : "Frametop");
    s->keys_pc = pc;
    s->relay_sent = t;
    char msg[40];
    snprintf(msg, sizeof msg, "keyboard %s %d %d %d %d %d %d", desktop ? "desktop" : "steam", shown ? 1 : 0, paused ? 1 : 0,
             wheel ? 1 : 0, pc, floats, window);
    relay_send(s, msg);
}

// How often a screen gets its frame callback (ms; 0 every tick). KWin draws a screen only
// after its callback, and its apps wait for theirs, so this is the screen's frame rate:
// full where you look (ft_vr_screen_attention) and for a video, lower for the rest of what
// you see, and about once a second for what you don't (hidden, behind you, paused for a VR
// game). A screen nothing changes on costs nothing at any rate: KWin commits only when
// something on it moved. A remote viewer ("watch") sees every screen at full rate, and a
// screen someone in a Together room watches (share.h) is drawn as one in view at the least.
static uint32_t frame_interval(struct server *s, struct screen *sc, uint32_t t) {
    if ((int32_t)(s->watch_until - t) > 0) return 0;
    enum ft_attention a = ft_vr_screen_attention(sc->index);
    if (a == FT_HIDDEN && ft_share_wanted(sc->index)) a = FT_IN_VIEW;
    if (a == FT_IN_VIEW && (int32_t)(sc->video_until - t) > 0) a = FT_FOCUSED;
    if (a != FT_FOCUSED && t - s->typed_ms < 1500 &&
        s->seat->keyboard_state.focused_surface == sc->toplevel->base->surface)
        a = FT_FOCUSED;  // typing on it while looking elsewhere
    const int hz = s->rate[a];
    return hz > 0 ? 1000 / hz : 0;
}

static int64_t mono_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

// Ticks come once per display frame, phase_ms after its vsync: KWin gets its frame callbacks
// early in the frame and has the rest of it to draw before vrcompositor takes the panels.
// The vsync is read from SteamVR once a second, and the ticks run at absolute times between
// reads, so they keep their place (a timer set again after each tick, as before, slid
// through the frame and came about 85 times a second at 90 Hz). Without SteamVR's timing
// they still come at the display's rate (90 Hz until known). While paused, every 100 ms, unless a
// panel floats in the game: its video wants every frame.
static void schedule(struct server *s) {
    const int64_t now = mono_ns();
    int64_t next;
    if (ft_vr_idle()) {
        next = now + 100000000LL;
    } else {
        double since, hz;
        if (now - s->synced_ns >= 1000000000LL) {
            s->synced_ns = now;
            if (ft_vr_vsync(&since, &hz)) {
                const int64_t period = (int64_t)(1e9 / hz);
                if (llabs(period - s->period_ns) > 100000) wlr_log(WLR_INFO, "display at %.1f Hz", hz);
                s->period_ns = period;
                s->base_ns = now - (int64_t)(since * 1e9) + (int64_t)(s->phase_ms * 1e6);
                while (s->base_ns > now) s->base_ns -= s->period_ns;
            }
        }
        next = s->base_ns + ((now - s->base_ns) / s->period_ns + 1) * s->period_ns;
    }
    struct itimerspec its = {.it_value = {.tv_sec = next / 1000000000LL, .tv_nsec = next % 1000000000LL}};
    timerfd_settime(s->tick_fd, TFD_TIMER_ABSTIME, &its, NULL);
}

// Each tick: SteamVR events, and frame callbacks for screens that committed and are due.
static void release_all_keys(struct server *s, char *reply, int size);
static int tick(int fd, uint32_t mask, void *data) {
    struct server *s = data;
    const bool denied = s->vr && !ft_pin_allowed();
    if (denied && !s->pin_denied) {
        char reply[256];
        release_all_keys(s, reply, sizeof reply);
        release_relay_buttons(s, "Steam PIN locked");
        release_seat_buttons(s, "Steam PIN locked");
        s->controller_click.held = s->controller_click.dragging = false;
        s->controller_click.buttons = 0;
        spot_dismiss(s, "Steam PIN locked");
        relay_send(s, "kbpanel hide");
        s->keys_clicked = s->keys_desktop = false;
        wlr_seat_pointer_notify_clear_focus(s->seat);
        s->pointer_focus = NULL;
        wlr_seat_keyboard_notify_clear_focus(s->seat);
        keys_update(s);
    }
    s->pin_denied = denied;
    uint64_t expirations;
    const ssize_t got = read(fd, &expirations, sizeof expirations);  // clears it; how many doesn't matter
    (void)got;
    for (int i = 0; i < MAX_SCREENS; ++i) {  // a hold ended: the newest buffer goes up
        struct screen *sc = s->screens[i];
        if (!sc || !sc->pending || ft_vr_screen_held(i)) continue;
        struct wlr_buffer *buffer = sc->pending;
        sc->pending = NULL;
        if (buffer == sc->held) wlr_buffer_unlock(buffer);
        else present(sc, buffer);
    }
    ft_vr_poll(handle_vr_event, s);
    ft_remote_tick();
    ft_apppanels_tick();
    ft_share_tick();
    if (s->relay_buttons.held && !relay_can_press(s))
        release_relay_buttons(s, ft_vr_paused() ? "paused" : "its screen hid");
    if ((s->peer.buttons || s->peer.n_keys) && ft_vr_paused()) peer_command(s, "letgo");
    if (++s->ticks % 9 == 0) {
        keys_update(s);
        // (again till its "fullkb 0": it would keep SteamVR's laser on, and the controllers from the pad)
        if (ft_vr_gamepad_on() && fullkb(s) && s->fullkb_open) {
            wlr_log(WLR_INFO, "Full Keyboard closed (gamepad mode)");
            relay_send(s, "kbpanel hide");
            s->fullkb_open = false, s->kb_close_at = 0;
        }
    }
    if (s->ticks % 450 == 0) ft_log_check(s->log_path, FT_LOG_CAP, FT_LOG_KEEP);
    if (s->kb_close_at && s->ticks >= s->kb_close_at) {
        s->kb_close_at = 0;
        if (fullkb(s) && s->fullkb_open) {
            wlr_log(WLR_INFO, "Full Keyboard closed (the text field lost focus)");
            relay_send(s, "kbpanel hide");
            s->fullkb_open = false;
        }
    }
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    const uint32_t t = now_ms();
    // Due within half a tick counts as due, so 15 Hz is every 6th tick at 90 Hz, not 7th.
    const uint32_t slack = ft_vr_idle() ? 50 : (uint32_t)(s->period_ns / 2000000);
    for (int i = 0; i < MAX_SCREENS; ++i) {
        struct screen *sc = s->screens[i];
        if (!sc || !sc->frame_pending || t - sc->frame_sent + slack < frame_interval(s, sc, t)) continue;
        sc->frame_pending = false;
        sc->frame_sent = t;
        wlr_surface_send_frame_done(sc->toplevel->base->surface, &now);
    }
    schedule(s);
    return 0;
}

static int child_exited(int sig, void *data) {
    struct server *s = data;
    int status;
    pid_t pid;
    while ((pid = waitpid(-1, &status, WNOHANG)) > 0)
        if (ft_remote_child(pid, status) || ft_share_child(pid, status)) {
            continue;
        } else if (pid == s->child) {
            wlr_log(WLR_INFO, "session exited");
            wl_display_terminate(s->display);
        }
    return 0;
}

static bool key_held(const struct wlr_keyboard *kb, uint32_t code) {
    for (size_t i = 0; i < kb->num_keycodes; i++)
        if (kb->keycodes[i] == code) return true;
    return false;
}

// One key to the focused screen, through the seat's keyboard so its xkb state and
// modifiers stay right. With no screen focused, wlroots would drop it: a release waits for
// the next focus instead (keyboard_enter).
static void send_key(struct server *s, uint32_t code, int pressed) {
    s->typed_ms = now_ms();
    if (!ft_keyboard_key(&s->keyboard, code, pressed, now_ms())) {
        wlr_log(WLR_INFO, "key %u pressed again while it's down: ignored", code);
        return;
    }
    if (!s->seat->keyboard_state.focused_surface) {
        if (!pressed) {
            ft_lost_keys_add(&s->lost_keys, code);
            wlr_log(WLR_INFO, "key %u released with no screen focused: it goes with the next focus", code);
        }
        return;
    }
    wlr_seat_keyboard_notify_modifiers(s->seat, &s->keyboard.modifiers);
    wlr_seat_keyboard_notify_key(s->seat, now_ms(), code,
                                 pressed ? WL_KEYBOARD_KEY_STATE_PRESSED : WL_KEYBOARD_KEY_STATE_RELEASED);
}

// Keyboard focus to a screen (a click, a spin, or the focused screen closing), the releases
// that came with no screen focused, so KWin lets go of those keys (a modifier several times:
// FT_MODIFIER_RELEASES), and the modifiers held now, so a Meta+click on a screen that didn't
// have focus is still one.
static void keyboard_enter(struct server *s, struct wlr_surface *surface) {
    wlr_seat_keyboard_notify_enter(s->seat, surface, NULL, 0, NULL);
    if (s->seat->keyboard_state.focused_surface != surface) return;
    uint32_t code;
    while ((code = ft_lost_keys_take(&s->lost_keys))) {
        if (key_held(&s->keyboard, code)) continue;  // down again since: its release comes later
        for (int n = ft_is_modifier(code) ? FT_MODIFIER_RELEASES : 1; n; --n)
            wlr_seat_keyboard_notify_key(s->seat, now_ms(), code, WL_KEYBOARD_KEY_STATE_RELEASED);
        wlr_log(WLR_INFO, "key %u released on the desktop (it came up with no screen focused)", code);
    }
    wlr_seat_keyboard_notify_modifiers(s->seat, &s->keyboard.modifiers);
}

// Every key ft-screens holds comes up, on the focused screen (or with the next focus).
static void release_keys(struct server *s, const char *why) {
    if (!remote_index(s->peer.screen)) ft_peer_keys_gone(&s->peer);  // someone else's in a Together room are among them
    for (size_t n = s->keyboard.num_keycodes; n && s->keyboard.num_keycodes; --n) {
        const uint32_t code = s->keyboard.keycodes[0];
        send_key(s, code, 0);
        wlr_log(WLR_INFO, "key %u released (%s)", code, why);
    }
}

// "keys release" (the input relay's release_keys, Ctrl+Alt+Shift+Esc by default, and a relay
// that starts): every key comes up wherever it may be held. Frunner's (its search repeats a
// held key), the keys ft-screens holds, and a remote screen's; every modifier,
// FT_MODIFIER_RELEASES times, in ft-screens' state and in KWin, whether ft-screens holds it or
// not (KWin can hold one ft-screens let go, or count one press twice); then the focused screen
// gets the keyboard again, which KWin takes as a fresh start.
static void release_all_keys(struct server *s, char *reply, int size) {
    const size_t held = s->keyboard.num_keycodes;
    const uint32_t stuck = s->keyboard.modifiers.depressed;
    if (spot_open(s)) spot_send(s, "keys release");
    if (s->key_remote >= 0 && ft_remote_is(s->key_remote)) ft_remote_blur(s->key_remote);
    s->waiting.n = 0;  // (nothing has them down: there is nothing to let go)
    release_keys(s, "release all keys");
    // ...and ft-screens' own idea of them (window drag's Super, a carry's Ctrl and Alt): a relay that
    // restarted with one held never sends its release
    static const uint32_t mods[] = {KEY_LEFTCTRL, KEY_RIGHTCTRL, KEY_LEFTALT, KEY_RIGHTALT, KEY_LEFTSHIFT, KEY_RIGHTSHIFT, KEY_LEFTMETA, KEY_RIGHTMETA};
    for (size_t i = 0; i < sizeof mods / sizeof *mods; ++i) ft_vr_key(mods[i], 0);
    ft_keyboard_release_modifiers(&s->keyboard, now_ms());
    struct wlr_surface *focus = s->seat->keyboard_state.focused_surface;
    for (size_t i = 0; i < sizeof ft_modifier_keys / sizeof *ft_modifier_keys; ++i) {
        if (!focus) {
            ft_lost_keys_add(&s->lost_keys, ft_modifier_keys[i]);
            continue;
        }
        for (int n = 0; n < FT_MODIFIER_RELEASES; ++n)
            wlr_seat_keyboard_notify_key(s->seat, now_ms(), ft_modifier_keys[i], WL_KEYBOARD_KEY_STATE_RELEASED);
    }
    if (focus) {
        wlr_seat_keyboard_notify_clear_focus(s->seat);
        keyboard_enter(s, focus);
    }
    wlr_log(WLR_INFO, "release all keys: %zu held here, modifiers 0x%x down, every modifier released%s", held,
            stuck, focus ? "" : " with the next focus");
    snprintf(reply, size, "ok released %zu, modifiers were 0x%x", held, stuck);
}

// The input relay's mouse buttons (relay-buttons.h) can be pressed: the pointer is on a
// screen that shows, and nothing's paused.
static bool relay_can_press(struct server *s) {
    return s->pointer_focus && !ft_vr_paused() && ft_vr_screen_visible(s->pointer_focus->index);
}

// A mouse button from the input relay (pointer mode passes a mouse's side button through as
// a key, for Back): to the screen the pointer is on, like a laser's click, wherever typing goes.
static void relay_button(struct server *s, uint32_t code, bool pressed, char *reply, int size) {
    // On a remote screen (the 3D mouse's laser on it: ft_vr_mouse_screen() gives only one that
    // shows, with nothing paused), its stream takes the button, as it takes a laser's click
    // (ft-stream sends BTN_SIDE and BTN_EXTRA as X1 and X2, Back and Forward). The release goes
    // to the stream the press went to, wherever the pointer is by then.
    const int b = (int)code - BTN_LEFT;
    if (b >= 0 && b < 8) {
        int remote = -1;
        if (pressed) {
            const int screen = ft_vr_mouse_screen();
            if (screen >= 0 && ft_remote_is(screen) && !s->relay_remote[b]) remote = screen;
        } else if (s->relay_remote[b]) {
            remote = s->relay_remote[b] - 1;
        }
        if (remote >= 0) {
            if (pressed && code == BTN_LEFT) {
                spot_dismiss(s, "click");
                typing_to(s, remote);
                remote_clicked(s, remote);
            }
            s->relay_remote[b] = pressed ? remote + 1 : 0;
            struct ft_event e = {.type = FT_BUTTON, .screen = remote, .x = -1, .y = -1, .button = code, .pressed = pressed};
            ft_remote_event(&e);  // a remote that went meanwhile: nothing to release
            return (void)snprintf(reply, size, "ok");
        }
    }
    if (pressed && relay_can_press(s)) own_hand(s);
    // The 3D mouse's click takes the typing where it lands, as a laser's does (handle_vr_event):
    // without this, typing stayed on the remote screen clicked by laser last.
    if (pressed && code == BTN_LEFT && relay_can_press(s)) {
        spot_dismiss(s, "click");
        typing_to(s, s->pointer_focus->index);
    }
    if (!ft_relay_button(&s->relay_buttons, code, pressed, relay_can_press(s)))
        return (void)snprintf(reply, size, pressed ? "ok no pointer, or held" : "ok not held");
    wlr_seat_pointer_notify_button(s->seat, now_ms(), code,
                                   pressed ? WL_POINTER_BUTTON_STATE_PRESSED : WL_POINTER_BUTTON_STATE_RELEASED);
    wlr_seat_pointer_notify_frame(s->seat);
    snprintf(reply, size, "ok");
}

// ...and released by us when the pointer leaves the screens, its screen hides or closes, or
// everything pauses: before the pointer leaves that screen, so KWin gets the releases.
static void release_relay_buttons(struct server *s, const char *why) {
    if (!s->relay_buttons.held) return;
    uint32_t code;
    while ((code = ft_relay_buttons_take(&s->relay_buttons))) {
        wlr_seat_pointer_notify_button(s->seat, now_ms(), code, WL_POINTER_BUTTON_STATE_RELEASED);
        wlr_log(WLR_INFO, "relay button %u released (%s)", code, why);
    }
    wlr_seat_pointer_notify_frame(s->seat);
}

// Release every button the seat still holds, to the surface it was pressed on. wlroots
// counts presses of the same button (n_pressed) and sends the release with the last one,
// so release the first button until the seat's list is empty.
static void release_seat_buttons(struct server *s, const char *why) {
    struct wlr_seat_pointer_state *ps = &s->seat->pointer_state;
    if (!ps->button_count || !ps->focused_surface) return;
    if (!remote_index(s->peer.screen)) ft_peer_buttons_gone(&s->peer);  // someone else's in a Together room are among them
    while (ps->button_count) {
        const uint32_t code = ps->buttons[0].button;
        const bool last = ps->buttons[0].n_pressed == 1;
        wlr_seat_pointer_notify_button(s->seat, now_ms(), code, WL_POINTER_BUTTON_STATE_RELEASED);
        if (last) wlr_log(WLR_INFO, "button %u released (%s)", code, why);
    }
    wlr_seat_pointer_notify_frame(s->seat);
}

// ---------------------------------------------------------------- input from a Together room

// What peerinput.h asks of the desktop. Its own screens, not a floating window's output; and
// another machine's display on a stream (remote.h), which ft-roominput names only for a window
// of the wearer's PC that the room was given. A remote screen's number is never one of the
// desktop's, also once it has gone: what they held there is never let go on the desktop.
static bool peer_size(void *ctx, int screen, int *width, int *height) {
    const struct server *s = ctx;
    if (remote_index(screen)) return ft_remote_peer_size(screen, width, height);
    if (screen < 0 || screen >= s->n_config || !s->screens[screen]) return false;
    *width = s->config[screen].width, *height = s->config[screen].height;
    return true;
}

// Their pointer goes to the seat as the wearer's does, but for where typing goes: their click
// takes KWin's keyboard focus to its screen (seat_event), not the typing away from Steam,
// frunner's search or a remote display.
static void peer_pointer(void *ctx, const struct ft_event *e) {
    if (remote_index(e->screen)) ft_remote_peer_event(e);
    else seat_event(ctx, e);
}

// Each remote display is a seat of its own: the host takes a release only through the stream
// the press came through (g_pressed_on in remote.c).
static int peer_seat(void *ctx, int screen) {
    (void)ctx;
    return remote_index(screen) ? screen + 1 : 0;
}

// Whether someone else's pointer is on a display of the machine that remote screen `screen` is of.
static bool peer_at_host(const struct server *s, int screen) {
    const char *theirs = remote_index(s->peer.screen) ? ft_remote_host(s->peer.screen) : NULL, *host = ft_remote_host(screen);
    return theirs && host && *host && !strcmp(theirs, host);
}

// Their key goes down only where the wearer's would go now: typing is the desktop's, and on
// the screen they were given. Not one that is down already (the wearer's, whose release would
// then be theirs). A release always goes, of a key that is down. On another machine's display
// the key goes where that machine's typing is, which is its own to say.
static bool peer_key(void *ctx, int screen, uint32_t code, bool pressed) {
    struct server *s = ctx;
    if (remote_index(screen)) return ft_remote_peer_key(screen, code, pressed), true;
    if (!pressed) {
        if (key_held(&s->keyboard, code)) send_key(s, code, 0);
        return true;
    }
    if (!s->keys_desktop || spot_open(s) || (s->key_remote >= 0 && ft_remote_is(s->key_remote))) return false;
    if (screen < 0 || screen >= s->n_config || !s->screens[screen] || key_held(&s->keyboard, code) ||
        s->seat->keyboard_state.focused_surface != s->screens[screen]->toplevel->base->surface) return false;
    send_key(s, code, 1);
    return true;
}

static struct ft_peer_desk peer_desk(struct server *s) {
    return (struct ft_peer_desk){s, peer_size, peer_seat, peer_pointer, peer_key};
}

// The wearer's own hand is on the desktop, or on the machine someone else is at through a
// window of it: a click, a scroll, a drag, a spin to the front, a key. What someone else holds
// comes up, and ft-together hears "control own" while it may give a screen to someone (its
// desk: together/room/desk.h).
static void own_hand(struct server *s) {
    static struct ft_sock_log to = {FT_SOCK_TOGETHER, 0, 0, 0};
    const struct ft_peer_desk desk = peer_desk(s);
    if (ft_peer_own(&s->peer, &desk, now_ms())) sock_send(s, &to, "control own");
}

// "peer ..." from ft-roominput: what ft-together passed on of the others' input (peerinput.h).
// Nothing of it while everything is paused, but letting go.
static const char *peer_command(struct server *s, const char *words) {
    const struct ft_peer_desk desk = peer_desk(s);
    if (ft_vr_paused() && strcmp(words, "letgo")) return "error paused";
    return ft_peer_command(&s->peer, &desk, words, now_ms());
}

// Keys from the input relay (physical keyboards): "key <evdev code> <1 press|0 release>".
// They go to the screen KWin has keyboard focus on (the last one clicked), while typing
// goes to the desktop (keys_update). The release of a key the desktop got the press for
// always goes through, or the key stays held there (a modifier held as typing moves to
// Steam would otherwise modify every key typed after it). Mouse buttons go where the
// pointer is instead (relay_button), and codes that are neither go nowhere.
// A word after the value says otherwise (waiting-keys.h): "here" is for the desktop though a
// remote screen has the typing (a Meta combination its computer isn't given), and "held" is a
// modifier nothing gets yet, noted only, until a click takes it along or the relay sends it.
static void handle_key(struct server *s, uint32_t code, int value, enum ft_key_to to, char *reply, int size) {
    if (s->vr && !ft_pin_allowed()) return (void)snprintf(reply, size, "error Steam PIN locked");
    if (to == FT_KEY_HELD) {
        if (value == 1 && !ft_is_modifier(code)) return (void)snprintf(reply, size, "error only a modifier waits");
        if (value == 1 && ft_waiting_keys_add(&s->waiting, code)) {
            ft_vr_key(code, 1);
            return (void)snprintf(reply, size, "ok held");
        }
        if (value == 0 && ft_waiting_keys_drop(&s->waiting, code)) {
            ft_vr_key(code, 0);
            return (void)snprintf(reply, size, "ok held");
        }
        if (value) return (void)snprintf(reply, size, "ok repeat ignored");
        to = FT_KEY_TYPING;  // the release of one a click took where it went: as any key's
    }
    // (one the relay sends after all, with the key it was for, no longer waits)
    if (to == FT_KEY_TYPING) ft_waiting_keys_drop(&s->waiting, code);
    ft_vr_key(code, value);
    // a gamescope app repeats nothing itself (synthetic keys): its repeats go to it as presses
    if (value == 2) return (void)snprintf(reply, size, ft_vr_app_key(code, 2, spot_open(s)) ? "ok app" : "ok repeat ignored");  // KWin repeats itself
    if (ft_vr_carry_key(code, value)) return (void)snprintf(reply, size, "ok the carry's");
    if (ft_vr_app_key(code, value, spot_open(s))) return (void)snprintf(reply, size, "ok app");
    const enum ft_relay_key kind = ft_relay_key_kind(code);
    if (kind == FT_RELAY_BUTTON) {
        relay_button(s, code, value != 0, reply, size);
        return;
    }
    if (kind == FT_RELAY_DROP) return (void)snprintf(reply, size, "ok not a key or mouse button");
    // Frunner's search has the typing, except for the release of a key the desktop holds.
    if (spot_open(s) && (value || !key_held(&s->keyboard, code))) {
        char msg[32];
        snprintf(msg, sizeof msg, "key %u %d", code, value);
        spot_send(s, msg);
        return (void)snprintf(reply, size, "ok frunner");
    }
    // A remote screen has the typing, except for the release of a key the desktop holds.
    if (to != FT_KEY_HERE && s->key_remote >= 0 && ft_remote_is(s->key_remote) &&
        (value || !key_held(&s->keyboard, code))) {
        if (value && peer_at_host(s, s->key_remote)) own_hand(s);
        ft_remote_key(s->key_remote, code, value != 0);
        return (void)snprintf(reply, size, "ok remote");
    }
    if (value || !key_held(&s->keyboard, code)) {
        if (!s->seat->keyboard_state.focused_surface) return (void)snprintf(reply, size, "ok no focus");
        if (!s->keys_desktop) return (void)snprintf(reply, size, "ok typing goes to Steam");
    }
    if (value) own_hand(s);
    send_key(s, code, value);
    snprintf(reply, size, "ok");
}

// The keyboard is Full Keyboard (keyboard/). The input relay sends "vrkeyboard show" when a
// text field on the desktop gets focus (and its setting allows), "vrkeyboard show steam" when
// Steam asks its own keyboard to open (a text field of Steam's, a game: Full Keyboard is the
// keyboard there too), "vrkeyboard hide" when the field loses focus or Steam puts its own
// away, and "vrkeyboard toggle" for a mapped button; ft-layout sends "vrkeyboard close" when
// it resets the layout. They go to Full Keyboard through the relay ("kbpanel show|hide"); whether
// it's up comes back with its next "fullkb". A hide closes only a keyboard a text field opened,
// and waits a moment, so moving between text fields doesn't close and reopen it. While Full
// Keyboard isn't running (no "fullkb" for 3 s), nothing opens: there's no other keyboard
// (docs/design.md).
// focused_screen: the screen KWin has keyboard focus on, for "debug" and "keys".
static int focused_screen(struct server *s) {
    struct wlr_surface *focus = s->seat->keyboard_state.focused_surface;
    for (int i = 0; i < MAX_SCREENS; ++i)
        if (s->screens[i] && s->screens[i]->toplevel->base->surface == focus) return i;
    if (s->pointer_focus) return s->pointer_focus->index;
    for (int i = 0; i < MAX_SCREENS; ++i)
        if (s->screens[i]) return i;
    return -1;
}

static void keyboard_command(struct server *s, const char *what, char *reply, int size) {
    const bool toggle = strcmp(what, "toggle") == 0;
    // "show steam": Steam asked for a keyboard (the relay's "kbsteam": a text field of Steam's
    // own, a game, its keyboard button). It opens with the screens hidden too: Steam's page and
    // a game are there without them.
    const bool steam = strcmp(what, "show steam") == 0;
    if (steam) what = "show";
    if (strcmp(what, "hide") && strcmp(what, "close") && strcmp(what, "show") && !toggle)
        return (void)snprintf(reply, size, "error show|show steam|hide|toggle|close");
    if (!fullkb(s)) {
        s->kb_close_at = 0;
        if (strcmp(what, "show") == 0 || toggle)
            wlr_log(WLR_INFO, "keyboard not opened (%s): Full Keyboard isn't running", toggle ? "button" : "text field");
        return (void)snprintf(reply, size, strcmp(what, "show") == 0 || toggle ? "ok no keyboard" : "ok");
    }
    if (strcmp(what, "hide") == 0) {
        if (s->fullkb_open && s->fullkb_auto && !s->kb_close_at) s->kb_close_at = s->ticks + 30;  // ~1/3 s
        return (void)snprintf(reply, size, "ok");
    }
    s->kb_close_at = 0;
    if (strcmp(what, "close") == 0 || (toggle && s->fullkb_open)) {
        if (s->fullkb_open) wlr_log(WLR_INFO, "Full Keyboard closed (%s)", toggle ? "button" : "reset");
        relay_send(s, "kbpanel hide");
        s->fullkb_open = false;
        return (void)snprintf(reply, size, toggle ? "ok closed" : "ok");
    }
    if (s->fullkb_open) return (void)snprintf(reply, size, "ok open");
    // Not in gamepad mode, where a text field's or Steam's ask would take the pad away; the button is
    // pressed on purpose, so the mode gives way to it.
    if (ft_vr_gamepad_on()) {
        if (!toggle) {
            wlr_log(WLR_INFO, "Full Keyboard not opened (%s): gamepad mode is on", steam ? "Steam asked" : "text field");
            return (void)snprintf(reply, size, "ok gamepad mode");
        }
        ft_vr_gamepad_leave("the keyboard was opened");
    }
    if (!steam && !toggle && !ft_vr_screens_shown()) {
        wlr_log(WLR_INFO, "Full Keyboard not opened (text field): the screens are hidden");
        return (void)snprintf(reply, size, "ok screens hidden");
    }
    const char *why = steam ? "Steam asked" : toggle ? "button" : "text field";
    wlr_log(WLR_INFO, "Full Keyboard open (%s)", why);
    // Where: keyboard/host/placement.py places it from this (an open one moves there again).
    char msg[320] = "kbpanel show", spot[300];
    if (ft_vr_keyboard_spot(spot, sizeof spot)) snprintf(msg, sizeof msg, "kbpanel show %s", spot);
    relay_send(s, msg);
    s->fullkb_open = true;
    s->fullkb_auto = !toggle;
    snprintf(reply, size, "ok opened");
}

// Where typing goes, for "debug" and "keys".
static const char *typing_target(struct server *s) {
    return spot_open(s) ? "frunner" : ft_vr_app_typing() ? "app" : s->key_remote >= 0 ? "remote" : s->keys_desktop ? "desktop"
           : s->keys_clicked ? "desktop (hidden)" : "steam";
}

// "keys": what ft-screens holds down and where it goes, for reports on stuck keys:
// "ok focus=<screen>|none typing=<where> keys=<codes>|- mods=<names>|- lost=<codes>|-
// waiting=<codes>|-". keys are the keys ft-screens has down (and KWin with them, unless it lost
// one), mods the modifiers in effect with them (locked ones too: Caps, NumLock), lost the
// releases still owed to KWin, sent with the next focus, and waiting the modifiers held that
// nothing has down yet (waiting-keys.h). Only the modifiers, Esc and Tab are named (ft_key_list).
static void keys_state(struct server *s, char *reply, int size) {
    static const char *const mod_names[] = {"Shift", "Caps", "Ctrl", "Alt", "NumLock", "Mod3", "Meta", "AltGr"};
    char keys[128], mods[96] = "-", lost[160], waiting[48];
    ft_key_list(s->keyboard.keycodes, s->keyboard.num_keycodes, keys, sizeof keys);
    ft_key_list(s->lost_keys.code, s->lost_keys.n, lost, sizeof lost);
    ft_key_list(s->waiting.code, s->waiting.n, waiting, sizeof waiting);
    const uint32_t m = wlr_keyboard_get_modifiers(&s->keyboard);
    for (unsigned i = 0, at = 0; i < 8 && at < sizeof mods; ++i)
        if (m & (1u << i)) at += snprintf(mods + at, sizeof mods - at, "%s%s", at ? "," : "", mod_names[i]);
    const int focus = s->seat->keyboard_state.focused_surface ? focused_screen(s) : -1;
    char where[16] = "none";
    if (focus >= 0) snprintf(where, sizeof where, "%d", focus + 1);
    snprintf(reply, size, "ok focus=%s typing=%s keys=%s mods=%s lost=%s waiting=%s", where, typing_target(s), keys, mods,
             lost, waiting);
}

// Control socket: abstract datagram @ft_screens. Here: "size <screen> <w> <h>" (a new
// resolution, live), "scale <screen> <s>" (KWin's scale for it, from ft-layout),
// "toplevels" (-> "ok <count>" and a line per KWin window: "<screen> <w>x<h> <commits>
// <title>"), "input <screen> move|down|up|leave [x y [left|right|middle]]" (pointer input
// as if from that panel, x and y in its pixels; for tests, mostly with --no-vr),
// "key <code> <value>", "peer ..." (input from the others in a Together room, from ft-roominput:
// peerinput.h), "pad ..." (gamepad mode's pad, from the input relay: to the remote screen
// SteamVR's Gamepad mode is for), "vrkeyboard show|show steam|hide|toggle|close" (Full Keyboard,
// from the input relay), "fullkb 0|1" (the relay: Full Keyboard runs, up or not), "kwinei 1"
// (the relay: a KWin screen's wheel goes to it, as "kwinscroll", for KWin's EIS),
// "voice ..." (dictation's notice, from ft-voiced: vrvoice.cpp),
// "notice SECONDS TITLE[|DETAIL]" and "notice off" (a notice in the wearer's view: vrnotice.cpp),
// "frunner on|off" (frunner's search has the typing; see spot_open), "typing desktop" (frunner
// launched an app), "keys" (what's held:
// keys_state), "keys release" (every key up: release_all_keys), and "click <overlay key>"
// (from the pointer helper: a mouse click landed on that panel, "-" for none); the rest is in
// vrcommand.cpp (ft_vr_command).
static int control_readable(int fd, uint32_t mask, void *data) {
    struct server *s = data;
    char buf[512], reply[2048];
    struct sockaddr_un from;
    socklen_t len = sizeof from;
    ssize_t n;
    while ((n = recvfrom(fd, buf, sizeof buf - 1, MSG_DONTWAIT, (struct sockaddr *)&from, &len)) > 0) {
        buf[n] = 0;
        // Drop input, not the running session's layout/float metadata. Ordinary
        // show/resume commands cannot clear the separate OpenVR security gate.
        if (s->vr && !ft_pin_allowed() &&
            (!strncmp(buf, "input ", 6) || !strncmp(buf, "key ", 4) || !strncmp(buf, "pad ", 4) || !strncmp(buf, "peer ", 5) ||
             !strncmp(buf, "wheel ", 6) || !strncmp(buf, "hwheel ", 7) || !strncmp(buf, "handscroll ", 11) || !strncmp(buf, "holdgrip ", 9) || !strncmp(buf, "vrkeyboard ", 11) || !strcmp(buf, "frunner on") ||
             !strcmp(buf, "typing desktop"))) {
            const char *locked = "error Steam PIN locked";
            if (len > offsetof(struct sockaddr_un, sun_path))
                sendto(fd, locked, strlen(locked), MSG_DONTWAIT, (struct sockaddr *)&from, len);
            len = sizeof from;
            continue;
        }
        unsigned code;
        int value, index, w, h;
        double scale;
        char tail;
        if (strcmp(buf, "pinlock?") == 0) {
            snprintf(reply, sizeof reply, "ok %s", !s->vr || !ft_pin_enabled() ? "disabled" :
                     ft_pin_allowed() ? "unlocked" : "locked");
        } else if (strcmp(buf, "controller-click?") == 0) {
            snprintf(reply, sizeof reply,
                "{\"supported\":true,\"threshold\":%.3f,\"held\":%s,\"dragging\":%s,\"suppressedMotions\":%lu,\"clicks\":%lu,\"drags\":%lu}",
                s->controller_click.threshold, s->controller_click.held ? "true" : "false",
                s->controller_click.dragging ? "true" : "false", s->controller_click.suppressed,
                s->controller_click.clicks, s->controller_click.drags);
        } else if (sscanf(buf, "controller-click %lf %c", &scale, &tail) == 1) {
            if (!isfinite(scale) || scale < 0 || scale > 64 || s->controller_click.buttons)
                snprintf(reply, sizeof reply, "error threshold or held controller button");
            else { s->controller_click.threshold = scale; snprintf(reply, sizeof reply, "ok"); }
        } else if (sscanf(buf, "size %d %d %d", &index, &w, &h) == 3) {
            // Screen resolutions are pixels; ft-floatd sends spares' logical dimensions.
            const int min_w = index - 1 < s->n_config ? 320 : 64, min_h = index - 1 < s->n_config ? 200 : 64;
            if (index < 1 || index > MAX_SCREENS || !s->screens[index - 1] || w < min_w || h < min_h || w > 16384 ||
                h > 16384) {
                snprintf(reply, sizeof reply, "error bad screen or size");
            } else {
                if (index - 1 < s->n_config) {
                    w += w & 1, h += h & 1;
                    s->config[index - 1].width = w, s->config[index - 1].height = h;
                    configure_screen(s->screens[index - 1]);
                } else {
                    // ft-floatd already sends logical dimensions for spares.
                    wlr_xdg_toplevel_set_size(s->screens[index - 1]->toplevel, w, h);
                }
                snprintf(reply, sizeof reply, "ok");
            }
        } else if (sscanf(buf, "scale %d %lf", &index, &scale) == 2) {
            if (index < 1 || index > MAX_SCREENS || !(scale >= 0.25 && scale <= 8)) {
                snprintf(reply, sizeof reply, "error bad screen or scale");
            } else {
                if (s->scale[index - 1] != scale) wlr_log(WLR_INFO, "screen %d: KWin scale %g", index, scale);
                double prev = s->scale[index - 1];
                s->scale[index - 1] = scale;
                ft_vr_screen_scale(index - 1, scale);
                struct screen *sc = s->screens[index - 1];
                if (sc) {
                    // KWin 6.6 applies a new preferred scale at the next configure. KWin 6.2 would
                    // make a configure after a scale change that many times bigger: none there.
                    wlr_fractional_scale_v1_notify_scale(sc->toplevel->base->surface, scale);
                    if (index - 1 < s->n_config && kwin_fractional(sc) && (fabs(scale - prev) > 1e-4 || !sc->logical))
                        configure_screen(sc);
                }
                snprintf(reply, sizeof reply, "ok");
            }
        } else if (strncmp(buf, "voice ", 6) == 0) {
            // Dictation's notice, from ft-voiced (no reply): vrvoice.cpp.
            if (s->vr) ft_vr_voice(buf + 6);
            len = sizeof from;
            continue;
        } else if (strncmp(buf, "notice ", 7) == 0) {
            // A notice in the wearer's view (vrnotice.cpp).
            if (!s->vr) snprintf(reply, sizeof reply, "error no VR");
            else snprintf(reply, sizeof reply, "%s", ft_vr_notice(buf + 7) ? "ok" : "error notice SECONDS TITLE[|DETAIL] | notice off");
        } else if (strncmp(buf, "pad ", 4) == 0) {
            // Gamepad mode's pad, from the input relay (no reply): the remote screen SteamVR's
            // Gamepad mode is for gets it (vr.cpp, "the gamepad pill"). ft-stream drops a blurred pad.
            const int pad = ft_vr_gamepad_screen();
            if (pad >= 0 && ft_remote_is(pad)) ft_remote_pad(pad, buf);
            len = sizeof from;
            continue;
        } else if (sscanf(buf, "wheel %d", &value) == 1) {
            // The 3D mouse's wheel, from the input relay while we said its laser is on a panel
            // (keys_update): notches, positive up. No reply. Scrolled as SteamVR's would be.
            const int screen = ft_vr_mouse_screen();
            // (during a carry it's the carried panel's, whatever panel the laser is on: ft_vr_carry_wheel)
            if (value && !ft_vr_carry_wheel(value)) {
                if (screen >= 0) {
                    struct ft_event e = {.type = FT_SCROLL, .screen = screen, .dy = -value};
                    handle_vr_event(&e, s);
                } else {
                    // a press just started, before the relay heard (keys_update, every ~100 ms): not lost
                    ft_vr_held_wheel(value, handle_vr_event, s);
                }
            }
            len = sizeof from;
            continue;
        } else if (strncmp(buf, "handscroll ", 11) == 0) {
            // A hand's three-finger scroll, from the hand controller driver or pointer helper. No reply.
            ft_vr_hand_scroll(buf + 11);
            len = sizeof from;
            continue;
        } else if (strncmp(buf, "holdgrip ", 9) == 0) {
            // The grip of the controller that holds a panel, from the input relay (holdgrip.py). No reply.
            ft_vr_hold_grip(buf + 9);
            len = sizeof from;
            continue;
        } else if (sscanf(buf, "hwheel %d", &value) == 1) {
            // The 3D mouse's horizontal wheel, from the input relay like "wheel": notches, positive
            // right. No reply. Only the panel the laser is on; a carry or a press just started drops it.
            const int screen = ft_vr_mouse_screen();
            if (value && screen >= 0) {
                struct ft_event e = {.type = FT_SCROLL, .screen = screen, .dx = value};
                handle_vr_event(&e, s);
            }
            len = sizeof from;
            continue;
        } else if (sscanf(buf, "key %u %d", &code, &value) == 2) {
            char word[8] = "";
            sscanf(buf, "key %*u %*d %7s", word);
            handle_key(s, code, value, ft_key_to_word(word), reply, sizeof reply);
            len = sizeof from;
            continue;  // no reply: keys are fire-and-forget
        } else if (strncmp(buf, "peer ", 5) == 0) {
            snprintf(reply, sizeof reply, "%s", peer_command(s, buf + 5));
        } else if (strncmp(buf, "vrkeyboard ", 11) == 0) {
            keyboard_command(s, buf + 11, reply, sizeof reply);
        } else if (!strcmp(buf, "kwinei 1") || !strcmp(buf, "kwinei 0")) {
            // The relay renews this every second, and revokes it on pause or disconnect.
            const bool ready = buf[7] == '1';
            if (ready && !kwin_ei(s)) wlr_log(WLR_INFO, "the desktop's wheel goes through KWin's EIS (the input relay)");
            s->kwinei_until = ready ? (now_ms() + 3000) | 1 : 0;
            len = sizeof from;
            continue;
        } else if (strcmp(buf, "fullkb 0") == 0 || strcmp(buf, "fullkb 1") == 0) {
            // From the input relay (unbound, no reply): Full Keyboard runs, and is up or not.
            if (!fullkb(s)) wlr_log(WLR_INFO, "Full Keyboard is the keyboard");
            s->fullkb_until = (now_ms() + 3000) | 1;
            s->fullkb_open = buf[7] == '1';
            if (!s->fullkb_open) s->fullkb_auto = false;
            len = sizeof from;
            continue;
        } else if (strncmp(buf, "input ", 6) == 0) {
            char what[8] = "", button[8] = "left";
            double x = 0, y = 0;
            const int got = sscanf(buf, "input %d %7s %lf %lf %7s", &index, what, &x, &y, button);
            struct ft_event e = {.screen = index - 1, .x = x, .y = y, .button = BTN_LEFT};
            if (strcmp(button, "right") == 0) e.button = BTN_RIGHT;
            else if (strcmp(button, "middle") == 0) e.button = BTN_MIDDLE;
            if (got >= 2 && strcmp(what, "leave") == 0) e.type = FT_LEAVE;
            else if (got >= 4 && strcmp(what, "move") == 0) e.type = FT_MOTION;
            else if (got >= 4 && (strcmp(what, "down") == 0 || strcmp(what, "up") == 0))
                e.type = FT_BUTTON, e.pressed = what[0] == 'd';
            else index = 0;
            if ((index < 1 || index > MAX_SCREENS || !s->screens[index - 1]) && !ft_remote_is(index - 1)) {
                snprintf(reply, sizeof reply, "error input <screen> move|down|up|leave [x y [button]]");
            } else {
                handle_vr_event(&e, s);
                snprintf(reply, sizeof reply, "ok");
            }
        } else if (sscanf(buf, "watch %d", &value) == 1) {
            // A remote viewer is watching for that many seconds (vnc-bridge.sh renews it).
            s->watch_until = now_ms() + (uint32_t)(value < 0 ? 0 : value > 60 ? 60 : value) * 1000;
            snprintf(reply, sizeof reply, "ok");
        } else if (sscanf(buf, "rates %d %d %d", &index, &w, &h) == 3) {
            // Frame rates in Hz: focused, in view, hidden (0: every display frame).
            if (index < 0 || w < 0 || h < 0 || index > 240 || w > 240 || h > 240) {
                snprintf(reply, sizeof reply, "error rates <focused> <in view> <hidden> (Hz, 0 full)");
            } else {
                s->rate[FT_FOCUSED] = index, s->rate[FT_IN_VIEW] = w, s->rate[FT_HIDDEN] = h;
                wlr_log(WLR_INFO, "frame rates: focused %d, in view %d, hidden %d (0 full)", index, w, h);
                snprintf(reply, sizeof reply, "ok");
            }
        } else if (sscanf(buf, "phase %lf", &scale) == 1) {
            // Ticks this long after the vsync (ms), for tuning.
            if (!(scale >= 0 && scale < 20)) snprintf(reply, sizeof reply, "error phase <ms after vsync>");
            else s->phase_ms = scale, s->synced_ns = 0, snprintf(reply, sizeof reply, "ok");
        } else if (strcmp(buf, "rates?") == 0) {
            // "ok <focused> <in view> <hidden> <display Hz> <phase ms> <watched>" and a line per
            // screen: "<screen> hidden|view|focused <ms between frames> <video 0|1>".
            static const char *names[] = {"hidden", "view", "focused"};
            const uint32_t t = now_ms();
            int at = snprintf(reply, sizeof reply, "ok %d %d %d %.1f %.1f %d", s->rate[FT_FOCUSED],
                              s->rate[FT_IN_VIEW], s->rate[FT_HIDDEN], 1e9 / s->period_ns, s->phase_ms,
                              (int32_t)(s->watch_until - t) > 0);
            for (int i = 0; i < MAX_SCREENS && at < (int)sizeof reply; ++i) {
                struct screen *sc = s->screens[i];
                if (!sc) continue;
                at += snprintf(reply + at, sizeof reply - at, "\n%d %s %u %d", i + 1,
                               names[ft_vr_screen_attention(i)], frame_interval(s, sc, t),
                               (int32_t)(sc->video_until - t) > 0);
            }
        } else if (strcmp(buf, "toplevels") == 0) {
            int n = 0, at = 0;
            for (int i = 0; i < MAX_SCREENS; ++i) n += s->screens[i] != NULL;
            at = snprintf(reply, sizeof reply, "ok %d", n);
            for (int i = 0; i < MAX_SCREENS && at < (int)sizeof reply; ++i) {
                const struct screen *sc = s->screens[i];
                if (!sc) continue;
                at += snprintf(reply + at, sizeof reply - at, "\n%d %dx%d %u %s", i + 1, sc->buffer_width,
                               sc->buffer_height, sc->commits, sc->toplevel->title ? sc->toplevel->title : "");
            }
        } else if (strncmp(buf, "click ", 6) == 0) {
            // A click on another panel or in empty space ("-") clears keyboard focus from the
            // desktop and its apps, so Frametop takes shortcuts back and an app with its own
            // shortcuts stays unfocused until clicked directly. Our own panels (the screens, their
            // controls) and Full Keyboard's leave it: a click on a screen arrives as a panel event,
            // and Full Keyboard types where typing goes. Steam's own windows as panels of ours
            // (frametop.steamdash, .steammenu, .steampopup: vrsteamwin.cpp) are Steam's.
            const char *key = buf + 6;
            if (strncmp(key, "org.framekeyboard.", 18) != 0 &&
                (strncmp(key, "frametop.", 9) != 0 || strncmp(key, "frametop.steam", 14) == 0)) {
                const bool had = s->keys_clicked || s->seat->keyboard_state.focused_surface != NULL;
                s->keys_clicked = false;
                set_key_remote(s, -1);   // (and a remote screen's keys let go: typing is Steam's, not the PC's)
                ft_vr_app_blur();
                spot_dismiss(s, "click");
                if (s->seat->keyboard_state.focused_surface) {
                    release_keys(s, "click outside");
                    wlr_seat_keyboard_notify_clear_focus(s->seat);
                }
                if (had) wlr_log(WLR_INFO, "click outside (%s): keyboard focus cleared", key);
                keys_update(s);
            }
            len = sizeof from;
            continue;
        } else if (strcmp(buf, "frunner on") == 0 || strcmp(buf, "frunner off") == 0) {
            // Frunner's search opened (renewed every second while open) or closed: it has the
            // typing meanwhile. A remote screen lets go of the keys it holds first.
            const bool on = strcmp(buf, "frunner on") == 0;
            if (on && !spot_open(s)) {
                if (s->key_remote >= 0 && ft_remote_is(s->key_remote)) ft_remote_blur(s->key_remote);
                wlr_log(WLR_INFO, "frunner open: typing goes to it");
            } else if (!on && spot_open(s)) {
                wlr_log(WLR_INFO, "frunner closed");
            }
            s->spot_until = on ? (now_ms() + SPOT_LEASE_MS) | 1 : 0;
            keys_update(s);
            snprintf(reply, sizeof reply, "ok");
        } else if (strcmp(buf, "typing desktop") == 0) {
            // Frunner launched an app (no click on a screen says so): typing goes to the desktop,
            // where KWin gives its window the keys. A click on another panel takes it from there.
            typing_to(s, s->seat->keyboard_state.focused_surface ? -1 : focused_screen(s));
            keys_update(s);
            snprintf(reply, sizeof reply, "ok");
        } else if (strcmp(buf, "keys") == 0) {
            keys_state(s, reply, sizeof reply);
        } else if (strcmp(buf, "keys release") == 0) {
            release_all_keys(s, reply, sizeof reply);
        } else if (strcmp(buf, "debug") == 0) {
            // ft-screens' side of scripts/report.sh's debug line; vr.cpp adds SteamVR's.
            char vr[1024] = "ok vr=off";
            if (s->vr) ft_vr_command("debug", vr, sizeof vr);
            snprintf(reply, sizeof reply,
                     "%s fullkb=%s typing=%s focused_screen=%d pointer_screen=%d", vr,
                     !fullkb(s) ? "off" : s->fullkb_open ? (s->fullkb_auto ? "open-auto" : "open") : "closed",
                     typing_target(s), focused_screen(s) + 1, s->pointer_focus ? s->pointer_focus->index + 1 : 0);
        } else if (!ft_remote_command(buf, reply, sizeof reply) && !ft_share_command(buf, reply, sizeof reply)) {
            ft_vr_command(buf, reply, sizeof reply);
        }
        if (len > offsetof(struct sockaddr_un, sun_path))
            sendto(fd, reply, strlen(reply), MSG_DONTWAIT, (struct sockaddr *)&from, len);
        len = sizeof from;
    }
    return 0;
}

static int open_control_socket(const char *name) {
    int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    struct sockaddr_un addr;
    const socklen_t len = ft_sock_addr(name, &addr);
    if (!len) {
        wlr_log(WLR_ERROR, "bad control socket name");
        close(fd);
        return -1;
    }
    if (bind(fd, (struct sockaddr *)&addr, len) != 0) {
        wlr_log(WLR_ERROR, "can't bind @%s (another ft-screens running?)", name);
        close(fd);
        return -1;
    }
    return fd;
}

static int stop(int sig, void *data) {
    wl_display_terminate(((struct server *)data)->display);
    return 0;
}

// ---------------------------------------------------------------- setup

static void keyboard_led(struct wlr_keyboard *kb, uint32_t leds) {}
static const struct wlr_keyboard_impl keyboard_impl = {.name = "ft-screens-keyboard", .led_update = keyboard_led};

struct surface_watch {
    struct server *server;
    struct wl_listener commit, destroy;
};
static void surface_watch_destroy(struct wl_listener *l, void *data) {
    struct surface_watch *w = wl_container_of(l, w, destroy);
    // A desynchronized child can commit and go before its toplevel's next commit.
    for (int i = 0; i < MAX_SCREENS; ++i) {
        struct screen *sc = w->server->screens[i];
        if (sc && sc->latest_surface == data) sc->latest_surface = NULL;
    }
    wl_list_remove(&w->commit.link);
    wl_list_remove(&w->destroy.link);
    free(w);
}
static void surface_watch_commit(struct wl_listener *l, void *data) {
    struct surface_watch *w = wl_container_of(l, w, commit);
    struct wlr_surface *surface = data;
    struct screen *sc = screen_for_surface(w->server, surface);
    if (sc && surface != sc->toplevel->base->surface) note_layer_buffer(sc, surface);  // screen_commit does it
}
static void surface_watch_new(struct wl_listener *l, void *data) {
    struct server *s = wl_container_of(l, s, new_surface);
    struct wlr_surface *surface = data;
    struct surface_watch *w = calloc(1, sizeof *w);
    w->server = s;
    w->commit.notify = surface_watch_commit;
    w->destroy.notify = surface_watch_destroy;
    wl_signal_add(&surface->events.commit, &w->commit);
    wl_signal_add(&surface->events.destroy, &w->destroy);
}

static bool setup_dmabuf(struct server *s) {
    struct stat st;
    const char *node = FT_RENDER_NODE;
    if (stat(node, &st) != 0) {
        wlr_log(WLR_ERROR, "no %s", node);
        return false;
    }
    struct wlr_linux_dmabuf_feedback_v1 fb = {.main_device = st.st_rdev};
    wl_array_init(&fb.tranches);
    struct wlr_linux_dmabuf_feedback_v1_tranche *tr = wlr_linux_dmabuf_feedback_add_tranche(&fb);
    tr->target_device = st.st_rdev;
    const uint32_t formats[] = {DRM_FORMAT_XRGB8888, DRM_FORMAT_ARGB8888};
    for (size_t f = 0; f < 2; ++f) {
        uint64_t mods[64];
        const int n = ft_vr_modifiers(formats[f], mods, 64);
        for (int i = 0; i < n; ++i) wlr_drm_format_set_add(&tr->formats, formats[f], mods[i]);
        wlr_log(WLR_INFO, "dmabuf: format 0x%x, %d modifiers SteamVR can import", formats[f], n);
    }
    struct wlr_linux_dmabuf_v1 *dmabuf = wlr_linux_dmabuf_v1_create(s->display, 4, &fb);
    wlr_linux_dmabuf_feedback_v1_finish(&fb);
    return dmabuf != NULL;
}

int main(int argc, char **argv) {
    // The event loop takes SIGINT, SIGTERM and SIGCHLD through a signalfd, which sees only a
    // signal that no thread took first. Blocked here, before any thread starts (OpenVR's, in
    // ft_vr_init), every thread has them blocked: else a stream's exit could go to another
    // thread and be lost, its ft-stream never reaped, and its panel's next stream "waiting its
    // turn" for good (host_busy; 2026-11-22). Children get an empty mask (child.c, RunTool).
    sigset_t loop_signals;
    sigemptyset(&loop_signals);
    sigaddset(&loop_signals, SIGINT);
    sigaddset(&loop_signals, SIGTERM);
    sigaddset(&loop_signals, SIGCHLD);
    sigprocmask(SIG_BLOCK, &loop_signals, NULL);
    struct server s = {0};
    // About 0.9 degrees on a 3.4 m wide 3440-pixel screen 2 m away; 8 (the first default,
    // about 0.2 degrees) needed a very still hand to click (headset test 2026-10-03).
    s.controller_click.threshold = 32;
    for (int i = 0; i < MAX_SCREENS; ++i) s.scale[i] = 1;
    s.key_remote = -1;
    s.mouse_last = -1;
    s.mouse_on = -1;
    s.parked_on = -1;
    s.kb_asked = -1;
    ft_peer_init(&s.peer);
    s.rate[FT_FOCUSED] = 0, s.rate[FT_IN_VIEW] = 15, s.rate[FT_HIDDEN] = 1;
    s.period_ns = 1000000000LL / 90;
    s.phase_ms = 1;
    const char *socket_name = "ft-screens-0", *control_name = FT_SOCK_SCREENS;
    char **command = NULL;
    bool quick_only = false;
    s.vr = true;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--socket") == 0 && i + 1 < argc) {
            socket_name = argv[++i];
        } else if (strcmp(argv[i], "--control") == 0 && i + 1 < argc) {
            control_name = argv[++i];
        } else if (strcmp(argv[i], "--log") == 0 && i + 1 < argc) {
            s.log_path = argv[++i];
        } else if (strcmp(argv[i], "--spares") == 0 && i + 1 < argc) {
            s.spares = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--no-vr") == 0) {
            s.vr = false;
        } else if (strcmp(argv[i], "--beside") == 0) {
            s.beside = true;
        } else if (strcmp(argv[i], "--quick-only") == 0) {
            quick_only = true;
        } else if (strcmp(argv[i], "--rates") == 0 && i + 1 < argc) {
            if (sscanf(argv[++i], "%d,%d,%d", &s.rate[FT_FOCUSED], &s.rate[FT_IN_VIEW], &s.rate[FT_HIDDEN]) != 3) {
                fprintf(stderr, "bad --rates %s (want FOCUSED,IN_VIEW,HIDDEN in Hz, 0 full)\n", argv[i]);
                return 2;
            }
        } else if (strcmp(argv[i], "--screen") == 0 && i + 1 < argc && s.n_config < MAX_SCREENS) {
            struct config *c = &s.config[s.n_config];
            c->metres = 0;
            double scale = 1.0;
            int n = sscanf(argv[++i], "%dx%d@%lfx%lf", &c->width, &c->height, &c->metres, &scale);
            if (n < 2 || c->width <= 0 || c->height <= 0) {
                fprintf(stderr, "bad --screen %s (want WxH@METRES)\n", argv[i]);
                return 2;
            }
            c->width += c->width & 1, c->height += c->height & 1;
            if (c->metres <= 0) c->metres = 1.5 * c->width / 1920.0;
            if (n == 4 && scale >= 0.25 && scale <= 8.0) s.scale[s.n_config] = scale;
            ++s.n_config;
        } else if (strcmp(argv[i], "--") == 0) {
            command = &argv[i + 1];
            break;
        } else {
            fprintf(stderr,
                    "usage: %s [--log FILE] [--socket NAME] [--control NAME] [--no-vr] [--beside] [--screen WxH@METRES[xSCALE]]... "
                    "[--spares N] [--rates F,V,H] [--quick-only] [-- COMMAND ARGS...]\n",
                    argv[0]);
            return 2;
        }
    }
    if (s.n_config == 0) s.config[s.n_config++] = (struct config){3440, 1440, 2.4};

    setvbuf(stdout, NULL, _IOLBF, 0);  // vr.cpp prints to stdout; keep it in order with the log
    if (s.log_path) {
        ft_log_rotate(s.log_path, FT_LOG_CAP, FT_LOG_KEEP);
        if (ft_log_open(s.log_path) != 0) fprintf(stderr, "can't write the log %s: %m\n", s.log_path), s.log_path = NULL;
    }
    {   // one log for many runs: where each starts, in wall-clock time (trackwatch's lines are too)
        const time_t wall = time(NULL);
        char when[64];
        strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S %z", localtime(&wall));
        printf("==== ft-screens started %s (pid %d)\n", when, (int)getpid());
    }
    wlr_log_init(WLR_INFO, NULL);
    if (quick_only) {
        // Its own name, so what asks whether the desktop runs (pgrep -x ft-screens) doesn't count it;
        // and before ft_vr_init, which reads the settings it leaves off (Steam's and gamescope's windows).
        prctl(PR_SET_NAME, "ft-quickaccess");
        ft_vr_quick_only();
    }
    if (s.vr && !ft_vr_init()) return 1;
    if (s.beside) ft_vr_beside();
    if (!s.vr) wlr_log(WLR_INFO, "--no-vr: running without SteamVR");

    s.display = wl_display_create();
    s.loop = wl_display_get_event_loop(s.display);
    ft_remote_init(s.loop, s.vr);
    if (s.vr) ft_apppanels_init(s.loop, FT_SOCK_PANELS);
    ft_share_init(s.loop, &share_buffers, &s);
    wl_list_init(&s.buffers);
    struct wlr_compositor *comp = wlr_compositor_create(s.display, 6, NULL);
    s.new_surface.notify = surface_watch_new;
    wl_signal_add(&comp->events.new_surface, &s.new_surface);
    wlr_subcompositor_create(s.display);
    // KWin 6.6's nested backend exits unless the host offers these. The names are the
    // Wayland interfaces; scripts/update-check.py looks for them in this binary.
    if (!wlr_fractional_scale_manager_v1_create(s.display, 1) ||
        !wlr_single_pixel_buffer_manager_v1_create(s.display) || !wlr_viewporter_create(s.display) ||
        !wlr_pointer_constraints_v1_create(s.display) || !wlr_presentation_create(s.display, NULL, 2)) {
        wlr_log(WLR_ERROR, "can't offer wp_fractional_scale_manager_v1, wp_single_pixel_buffer_manager_v1, wp_viewporter, "
                           "zwp_pointer_constraints_v1, or wp_presentation");
        return 1;
    }
    wlr_log(WLR_INFO, "host protocols: wl_compositor wl_subcompositor xdg_wm_base wl_shm wl_seat "
                      "zwp_linux_dmabuf_v1 wp_fractional_scale_manager_v1 wp_single_pixel_buffer_manager_v1 wp_viewporter "
                      "zwp_pointer_constraints_v1 wp_presentation");
    const uint32_t shm_formats[] = {DRM_FORMAT_ARGB8888, DRM_FORMAT_XRGB8888};  // wlroots wants DRM codes
    wlr_shm_create(s.display, 1, shm_formats, 2);
    if (!setup_dmabuf(&s)) return 1;
    wlr_data_device_manager_create(s.display);

    s.xdg_shell = wlr_xdg_shell_create(s.display, 3);
    s.new_toplevel.notify = new_toplevel;
    wl_signal_add(&s.xdg_shell->events.new_toplevel, &s.new_toplevel);
    s.decoration = wlr_xdg_decoration_manager_v1_create(s.display);
    s.new_decoration.notify = new_decoration;
    wl_signal_add(&s.decoration->events.new_toplevel_decoration, &s.new_decoration);

    s.seat = wlr_seat_create(s.display, "seat0");
    wlr_keyboard_init(&s.keyboard, &keyboard_impl, "ft-screens-keyboard");
    struct xkb_context *xkb = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    struct xkb_keymap *keymap = xkb_keymap_new_from_names(xkb, NULL, XKB_KEYMAP_COMPILE_NO_FLAGS);
    wlr_keyboard_set_keymap(&s.keyboard, keymap);
    xkb_keymap_unref(keymap);
    xkb_context_unref(xkb);
    wlr_seat_set_keyboard(s.seat, &s.keyboard);
    wlr_seat_set_capabilities(s.seat, WL_SEAT_CAPABILITY_POINTER | WL_SEAT_CAPABILITY_KEYBOARD);

    if (wl_display_add_socket(s.display, socket_name) != 0) {
        wlr_log(WLR_ERROR, "can't create socket %s (another ft-screens?)", socket_name);
        return 1;
    }
    char path[256];
    snprintf(path, sizeof path, "%s/%s", getenv("XDG_RUNTIME_DIR") ? getenv("XDG_RUNTIME_DIR") : "/tmp", socket_name);
    wlr_log(WLR_INFO, "listening on %s; %d screen(s) configured, %d spare(s)", path, s.n_config, s.spares);

    const int control = open_control_socket(control_name);
    if (control < 0) return 1;
    s.relay_fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    wl_event_loop_add_fd(s.loop, control, WL_EVENT_READABLE, control_readable, &s);

    s.tick_fd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
    s.base_ns = mono_ns();
    s.tick = wl_event_loop_add_fd(s.loop, s.tick_fd, WL_EVENT_READABLE, tick, &s);
    schedule(&s);
    wl_event_loop_add_signal(s.loop, SIGINT, stop, &s);
    wl_event_loop_add_signal(s.loop, SIGTERM, stop, &s);
    wl_event_loop_add_signal(s.loop, SIGCHLD, child_exited, &s);

    if (command && command[0]) {
        s.child = fork();
        if (s.child == 0) {
            setenv("WAYLAND_DISPLAY", path, 1);
            execvp(command[0], command);
            perror(command[0]);
            _exit(127);
        }
    }

    // Ahead of the desktop's programs for the CPU, after the session started (it would
    // inherit it): KWin waits for our ticks to draw. SteamOS lets users go to nice -8
    // (RLIMIT_NICE 28) once they raise their soft limit; without that, as before.
    if (s.vr) {
        struct rlimit rl;
        if (getrlimit(RLIMIT_NICE, &rl) == 0 && rl.rlim_cur < rl.rlim_max) {
            rl.rlim_cur = rl.rlim_max;
            setrlimit(RLIMIT_NICE, &rl);
        }
        if (setpriority(PRIO_PROCESS, 0, -5) != 0) wlr_log(WLR_INFO, "can't raise our priority (nice -5); running at 0");
    }

    wl_display_run(s.display);

    wlr_log(WLR_INFO, "stopping");
    // SteamVR first, while every buffer the panels show still exists (KWin's and the remote
    // streams'): vrcompositor leaves standby the moment we disconnect, and twice it drew a
    // remote panel's texture that was already gone (SIGBUS, 2026-10-07).
    ft_vr_shutdown();
    ft_apppanels_shutdown();
    ft_remote_shutdown();
    ft_share_shutdown();
    if (s.child > 0) kill(s.child, SIGTERM);
    wl_display_destroy_clients(s.display);
    // wlroots asserts that nothing still listens to its globals when they go.
    wl_list_remove(&s.new_toplevel.link);
    wl_list_remove(&s.new_decoration.link);
    wl_list_remove(&s.new_surface.link);
    wl_display_destroy(s.display);
    return 0;
}
