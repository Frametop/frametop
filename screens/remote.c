// Remote screens: displays of other machines as panels of their own (docs/remote-displays.md).
// Each is streamed by its own ft-stream process (stream/ft-stream.cpp, GPLv3, a separate
// program so this one stays MIT) or ft-appless process (stream/ft-appless.cpp, MIT, for
// apple:* macOS High Performance Screen Sharing displays), started here with one end of a
// SOCK_SEQPACKET socket pair as its fd 3 (child.h). ft-stream decodes into a ring of three RGBA buffers and hands their dmabufs
// over once; then "frame I" says buffer I holds a new picture. It goes to the panel through
// ft_vr_screen_present, like a KWin buffer, and the buffer shown before it goes back
// ("release"). The panel's pointer input, the keys typed while it has the keyboard, and how
// much of it you see ("attention") go the other way; the protocol is in ft-stream.cpp. A
// room's panel also hears "leave" when the pointer has left it (pointer_on, below).
//
// Commands (on @ft_screens, from ft-layout):
//   remote <N> start <client> <host> <app> <W>x<H> <fps> <kbit/s> <metres> [key=APP] [label]
//       runs remote screen N (FT_REMOTE_FIRST and up): ft-stream's client name (its paired
//       certificate), the host's address, what to stream (display:DEVICE, monitor, primary),
//       the stream's size and rate (kbit/s 0: ft-stream picks), the panel's width until the
//       layout says, and the panel's name. key=APP (a PC window's app): its tile memory's key
//       is that app's, not the window's, so its next window comes as this one was (tiled, or in
//       the room: vrtiles.cpp's TileKnown). Again with the same settings: nothing changes;
//       with others, the stream starts over.
//   remote <N> peer <panel> <W>x<H> <metres> [label]
//       (from ft-roompanels) remote screen N shows a panel someone shares in a Together room
//       (docs/together.md): its id there, its video's size, and the panel's width and name
//       here. Its program is ft-peerpanel (together/ft-peerpanel.cpp), which speaks ft-stream's
//       words and takes the video from ft-together; its client is "peer-<panel>", and it has
//       no host: nothing of a host's queue below holds for it.
//   remote <N> scale <S> [<W>x<H>] [answer]   a PC app window's scale as its PC has it now (0: its PC
//       takes none), for its bar's menu, and its size at it; its stream goes on. answer: to the scale
//       ft-screens asked ft-layout for.
//   remote <N> stop
//   remotes  -> "ok <count> <N>:<client>:<state>:<W>x<H> ..."   (state: queued, starting,
//               connecting, live, lost)
// A host's streams start one after another ("queued" until then), and none starts while a
// stream of the same display or host is still on its way out: see host_busy.
// A stream that ends starts again, after 2 s, then longer after quick failures (up to 30 s),
// unless it streamed a window that closed on the host: that panel goes. A window panel's
// first try again comes after 0.2 s, and so does one that left a dead or poor direct link.
// Its panel keeps the last picture meanwhile. ft-stream logs to
// $XDG_RUNTIME_DIR/frametop-remote-<N>.log.
#define _GNU_SOURCE
#include "remote.h"

#include "child.h"

#include <drm_fourcc.h>
#include <errno.h>
#include <linux/input-event-codes.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define WLR_USE_UNSTABLE
#include <wlr/util/log.h>

struct remote {
    bool used;
    int index;  // the screen's index (its number - 1)
    char client[64], host[64], app[192], label[96];
    char key[96];   // its tile memory's app ("app:APP": a PC window's, the same for each of the app's windows), or empty: app
    int width, height, fps, bitrate;
    double metres;
    pid_t pid;  // ft-stream, 0 when not running
    int fd;     // our end of its socket, -1 when not connected
    struct wl_event_source *source;
    struct ft_dmabuf ring[3];  // its buffers; each is also the key its SteamVR import is kept under
    bool have_ring;
    int shown;             // the ring buffer on the panel, -1 none
    unsigned owed;         // a bit for each ring buffer it hasn't heard is free (its socket was full)
    struct { const char *word; uint32_t code; } up[32];  // releases it hasn't heard: "button" and "key" words
    int n_up;
    char state[96];        // as ft-stream last said
    int attention;         // what it was last told, -1 nothing yet
    uint32_t restart_at;   // ms: start it then (0: not waiting to)
    uint32_t started_ms;
    int failures;          // quick ends in a row, for the back-off
    uint32_t quit_at;      // ms: it was asked to end then (0: it wasn't), for the SIGKILL
    bool free_size, local_shortcuts;  // opt-in, per app panel connection
    bool asks_shortcuts;   // ..."shortcuts desktop": it wants them itself (ft_remote_which)
    const char *away;      // the last word an app panel took of ft_remote_hold, NULL none yet
    bool attached;         // an app panel (apppanels.c): its program connected itself, so it never
                           // restarts here, and the panel goes when the connection closes
};

// How long an ft-stream asked to end gets before SIGKILL: its way out stops the connection, then
// releases a Remote Monitor over HTTP (15 s at most, stream/host.cpp).
#ifndef FT_REMOTE_QUIT_MS
#define FT_REMOTE_QUIT_MS 20000
#endif

static struct remote g_remotes[FT_REMOTE_MAX];
static struct wl_event_loop *g_loop;
static bool g_vr;
// ft-stream, ft-appless and ft-peerpanel (found at start: a rebuild replaces our own file)
static char g_stream[PATH_MAX], g_appless[PATH_MAX], g_peerpanel[PATH_MAX];
// Which remote screen each mouse button (BTN_LEFT + n) went down on, -1 none. Vibepollo takes a
// button's release only from the client that pressed it (mouse_press_owner in its input.cpp),
// so a window carried onto another of the host's displays is dropped through the stream it was
// picked up on: the release there went to the display under the laser, and the window stayed
// on the pointer (2026-10-07). The pointer's moves still go to the display it's on.
// kGone: that screen went with the button down. Its release is nobody's: another panel can have the number by then.
static int g_pressed_on[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
enum { kGone = -2 };

static uint32_t now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}

static struct remote *find(int index) {
    for (int i = 0; i < FT_REMOTE_MAX; ++i)
        if (g_remotes[i].used && g_remotes[i].index == index) return &g_remotes[i];
    return NULL;
}

// False: it didn't go (a program that reads nothing for a while has a full socket).
static bool say(struct remote *r, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static bool say(struct remote *r, const char *fmt, ...) {
    if (r->fd < 0) return false;
    char msg[600];
    va_list a;
    va_start(a, fmt);
    const int n = vsnprintf(msg, sizeof msg, fmt, a);
    va_end(a);
    return n > 0 && n < (int)sizeof msg && send(r->fd, msg, (size_t)n, MSG_NOSIGNAL | MSG_DONTWAIT) == n;
}

// Drops the ring's imports and closes its buffers (a new ring came, or the screen went).
static void forget_ring(struct remote *r) {
    if (!r->have_ring) return;
    for (int i = 0; i < 3; ++i) {
        ft_vr_forget(&r->ring[i]);
        close(r->ring[i].fd[0]);
    }
    r->have_ring = false;
    r->shown = -1;
    r->owed = 0;
}

// Ring buffers off the panel, said again every tick until each is heard: a program that never
// hears of one can't draw in it again.
static void say_released(struct remote *r) {
    for (int i = 0; i < 3; ++i)
        if (r->owed & 1u << i && say(r, "release %d", i)) r->owed &= ~(1u << i);
}

// Releases that a full socket didn't take, in order: said again every tick, and before anything
// else goes down, or the host would hold a button or a key nobody holds.
static bool say_up(struct remote *r) {
    int said = 0;
    while (said < r->n_up && say(r, "%s %u 0", r->up[said].word, r->up[said].code)) ++said;
    r->n_up -= said;
    memmove(r->up, r->up + said, (size_t)r->n_up * sizeof *r->up);
    return !r->n_up;
}

// A button or key (`word`: "button", "key", "peerkey") goes down or up.
static void say_press(struct remote *r, const char *word, uint32_t code, bool pressed) {
    if (say_up(r) && say(r, "%s %u %d", word, code, pressed ? 1 : 0)) return;
    if (pressed || r->fd < 0 || r->n_up == (int)(sizeof r->up / sizeof *r->up)) return;
    for (int i = 0; i < r->n_up; ++i)
        if (r->up[i].code == code && !strcmp(r->up[i].word, word)) return;
    r->up[r->n_up].word = word, r->up[r->n_up++].code = code;
}

static void disconnect(struct remote *r) {
    r->owed = 0, r->n_up = 0;
    if (r->source) wl_event_source_remove(r->source);
    r->source = NULL;
    if (r->fd >= 0) close(r->fd);
    r->fd = -1;
}

static void message(struct remote *r, const char *msg, const int *fds, int nfds) {
    unsigned w, h, format, offset, stride;
    unsigned long long modifier;
    int i;
    if (r->attached && !strcmp(msg, "resize free")) {
        r->free_size = true;
    } else if (r->attached && !strcmp(msg, "resize locked")) {
        r->free_size = false;  // (a drag scales the picture in its own shape, as a remote display's)
    } else if (r->attached && !strcmp(msg, "shortcuts local")) {
        r->local_shortcuts = true, r->asks_shortcuts = false;
    } else if (r->attached && !strcmp(msg, "shortcuts desktop")) {
        r->local_shortcuts = false, r->asks_shortcuts = true;
    } else if (strncmp(msg, "state ", 6) == 0) {
        snprintf(r->state, sizeof r->state, "%.95s", msg + 6);
        wlr_log(WLR_INFO, "remote %d (%s): %s", r->index + 1, r->client, r->state);
        if (strncmp(r->state, "live", 4) == 0) r->failures = 0;
        // On its way out by itself: its exit gets FT_REMOTE_QUIT_MS, as a stop's does. One that
        // hung there (the decoder's close, Disconnect Monitor) used to hold every display of its
        // host for good.
        if (strncmp(r->state, "lost", 4) == 0 && r->pid > 0 && !r->quit_at) r->quit_at = now_ms() | 1;
    } else if (sscanf(msg, "buffers %u %u %x %llx %u %u", &w, &h, &format, &modifier, &offset, &stride) == 6 &&
               nfds == 3 && w > 0 && h > 0 && w <= 16384 && h <= 16384) {
        forget_ring(r);
        for (int k = 0; k < 3; ++k) {
            r->ring[k] = (struct ft_dmabuf){.width = (int)w, .height = (int)h, .format = format,
                                            .modifier = modifier, .n_planes = 1};
            r->ring[k].offset[0] = offset, r->ring[k].stride[0] = stride, r->ring[k].fd[0] = fds[k];
        }
        r->have_ring = true;
        if (r->attached) r->width = (int)w, r->height = (int)h;
        wlr_log(WLR_INFO, "remote %d: %ux%u buffers, modifier 0x%llx", r->index + 1, w, h, modifier);
        return;  // the fds are the ring's now
    } else if (sscanf(msg, "frame %d", &i) == 1 && r->have_ring && i >= 0 && i < 3) {
        r->owed &= ~(1u << i);  // drawn in again: it isn't free now
        if (ft_vr_screen_present(r->index, &r->ring[i], &r->ring[i])) {
            if (r->shown >= 0 && r->shown != i) r->owed |= 1u << r->shown;
            r->shown = i;
        } else {
            r->owed |= 1u << i;
        }
        say_released(r);
    }
    for (int k = 0; k < nfds; ++k) close(fds[k]);
}

// A display the host says isn't there (404: a Remote Monitor or display that went) waits longer
// between tries than other failures: every 30 s for good filled the logs and took the host's one
// stream operation each time. Connect it again, and it tries at once.
#define FT_REMOTE_WAIT_MAX_MS 30000
#define FT_REMOTE_WAIT_404_MS 300000
// A window panel's stream that ends tries again at once: the host ends it when its window
// closed (Super+W on it), and the answer to that try (404) is what takes the panel away. It
// used to keep its last picture for the usual 2 s first.
#define FT_REMOTE_WINDOW_RETRY_MS 200
#define FT_REMOTE_MOVE_RETRY_MS 200

static void schedule_restart(struct remote *r) {
    const uint32_t ran = now_ms() - r->started_ms;
    r->failures = ran < 20000 ? r->failures + 1 : 0;
    const uint32_t most = strncmp(r->state, "lost 404", 8) == 0 ? FT_REMOTE_WAIT_404_MS : FT_REMOTE_WAIT_MAX_MS;
    uint32_t wait = 2000;
    for (int k = 1; k < r->failures && wait < most; ++k) wait *= 2;
    if (wait > most) wait = most;
    if (!strncmp(r->app, "window:", 7) && r->failures <= 1 && strncmp(r->state, "lost 404", 8) != 0)
        wait = FT_REMOTE_WINDOW_RETRY_MS;
    // It left a direct link that's gone (stream/ft-stream.cpp WatchLink): the picture has stood still
    // for seconds already, and the host answers on its own address.
    if (strcmp(r->state, "lost moving to the network") == 0) wait = FT_REMOTE_MOVE_RETRY_MS;
    r->restart_at = now_ms() + wait;
    if (!r->restart_at) r->restart_at = 1;
    wlr_log(WLR_INFO, "remote %d: starting it again in %.1f s", r->index + 1, wait / 1000.0);
}

static void drop(struct remote *r);

static int readable(int fd, uint32_t mask, void *data) {
    struct remote *r = data;
    for (;;) {
        char buf[512];
        char control[CMSG_SPACE(sizeof(int) * 4)];
        struct iovec iov = {buf, sizeof buf - 1};
        struct msghdr m = {.msg_iov = &iov, .msg_iovlen = 1, .msg_control = control, .msg_controllen = sizeof control};
        const ssize_t n = recvmsg(fd, &m, MSG_DONTWAIT | MSG_CMSG_CLOEXEC);
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) break;
        if (n <= 0 && r->attached) {  // an app panel's program closed it, or ended: the panel goes
            wlr_log(WLR_INFO, "remote %d: app panel %s closed", r->index + 1, r->app);
            drop(r);
            return 0;
        }
        if (n <= 0) {  // ft-stream is gone: its exit (SIGCHLD) sets up the restart
            wlr_log(WLR_INFO, "remote %d: stream closed", r->index + 1);
            if (strncmp(r->state, "lost", 4) != 0) snprintf(r->state, sizeof r->state, "lost");  // keeps the why
            if (r->pid > 0 && !r->quit_at) r->quit_at = now_ms() | 1;  // as for "lost" (message)
            disconnect(r);
            return 0;
        }
        buf[n] = 0;
        int fds[4], nfds = 0;
        for (struct cmsghdr *c = CMSG_FIRSTHDR(&m); c; c = CMSG_NXTHDR(&m, c)) {
            if (c->cmsg_level != SOL_SOCKET || c->cmsg_type != SCM_RIGHTS) continue;
            const int got = (int)((c->cmsg_len - CMSG_LEN(0)) / sizeof(int));
            for (int k = 0; k < got; ++k) {
                int f;
                memcpy(&f, CMSG_DATA(c) + k * sizeof(int), sizeof f);
                if (nfds < 4) fds[nfds++] = f;
                else close(f);
            }
        }
        message(r, buf, fds, nfds);
    }
    return 0;
}

// A panel of a Together room (the "peer" command): ft-peerpanel brings its pictures.
static bool is_peer(const struct remote *r) { return !strncmp(r->app, "peer:", 5); }
static bool is_apple(const struct remote *r) { return !strncmp(r->app, "apple:", 6); }

static void log_path(const struct remote *r, char *out, size_t size) {
    const char *runtime = getenv("XDG_RUNTIME_DIR");
    snprintf(out, size, "%s/frametop-remote-%d.log", runtime && *runtime ? runtime : "/tmp", r->index + 1);
}

// What SteamVR imports: the program allocates its ring with one of these.
static void say_modifiers(struct remote *r) {
    uint64_t mods[32];
    const int n = ft_vr_modifiers(DRM_FORMAT_ABGR8888, mods, 32);
    char msg[600];
    int at = snprintf(msg, sizeof msg, "modifiers");
    for (int k = 0; k < n && at < (int)sizeof msg - 20; ++k) at += snprintf(msg + at, sizeof msg - at, " %llx", (unsigned long long)mods[k]);
    send(r->fd, msg, (size_t)at, MSG_NOSIGNAL | MSG_DONTWAIT);
}

static bool start_stream(struct remote *r) {
    r->restart_at = 0;
    r->quit_at = 0;
    r->started_ms = now_ms();
    snprintf(r->state, sizeof r->state, "lost");
    char *exe = is_peer(r) ? g_peerpanel : is_apple(r) ? g_appless : g_stream, log[PATH_MAX];
    if (!*exe) return false;
    log_path(r, log, sizeof log);
    char size[32], fps[16], bitrate[16];
    snprintf(size, sizeof size, "%dx%d", r->width, r->height);
    snprintf(fps, sizeof fps, "%d", r->fps);
    snprintf(bitrate, sizeof bitrate, "%d", r->bitrate);
    char *stream[] = {exe,  "stream", r->host,  "--id", r->client, "--fd",      "3",     "--app", r->app,
                      "--size", size, "--fps", fps,     "--bitrate", bitrate, NULL};
    // The room's ft-together, when it isn't the usual one (tests).
    char *room = getenv("FT_TOGETHER_SOCKET");
    char *peer[] = {exe, "--panel", r->app + 5, "--fd", "3", room && *room ? "--socket" : NULL, room, NULL};
    r->fd = ft_child_spawn(is_peer(r) ? peer : stream, log, &r->pid);
    if (r->fd < 0) {
        wlr_log(WLR_ERROR, "remote %d: can't run %s: %s", r->index + 1, exe, strerror(errno));
        r->pid = 0;
        return false;
    }
    r->source = wl_event_loop_add_fd(g_loop, r->fd, WL_EVENT_READABLE, readable, r);
    r->attention = -1;
    snprintf(r->state, sizeof r->state, "starting");
    say_modifiers(r);
    wlr_log(WLR_INFO, "remote %d: started %s (pid %d) for %s on %s, %s at %d fps (log %s)", r->index + 1,
            is_peer(r) ? "ft-peerpanel" : is_apple(r) ? "ft-appless" : "ft-stream",
            r->pid, r->app, *r->host ? r->host : "the room", size, r->fps, log);
    return true;
}

// Asks a running ft-stream to end (it releases a Remote Monitor on the way out).
static void stop_stream(struct remote *r) {
    say(r, "quit");
    disconnect(r);
    if (r->pid <= 0) return;
    kill(r->pid, SIGTERM);
    if (!r->quit_at) r->quit_at = now_ms() | 1;
}

// On its way out, not reaped yet: asked to end (its socket closed), or it said it lost the
// stream. Its exit may still be releasing a Remote Monitor.
static bool leaving(const struct remote *o) { return o->pid != 0 && (o->fd < 0 || !strncmp(o->state, "lost", 4)); }

// Vibepollo takes one stream operation at a time ("Another stream operation is still
// running"), and a Remote Monitor appearing while another display's capture starts leaves that
// one without a picture (2026-10-07: three started at once, two never got a frame). So a host's
// streams start one after another: the next once the last is live, lost, or 20 s old. And not
// while one of the host's, or an old one of this display's, is on its way out: a stop and a
// start (ft-layout's route change, Connected off and on) had the new stream connecting while
// the old one released its Remote Monitor, two ft-streams for one display.
// A room's panel has no host: it waits only for an old program of its own screen.
static bool host_busy(const struct remote *r) {
    for (int i = 0; i < FT_REMOTE_MAX; ++i) {
        const struct remote *o = &g_remotes[i];
        if (o == r || o->pid == 0) continue;
        const bool host = *r->host && !strcmp(o->host, r->host);
        if (leaving(o) && (o->index == r->index || host)) return true;
        if (!o->used || !host) continue;
        const bool starting = !strncmp(o->state, "starting", 8) || !strncmp(o->state, "connecting", 10);
        if (starting && now_ms() - o->started_ms < 20000) return true;
    }
    return false;
}

void ft_remote_init(struct wl_event_loop *loop, bool vr) {
    g_loop = loop;
    g_vr = vr;
    if (!ft_child_path("FT_STREAM", "stream", "ft-stream", g_stream, sizeof g_stream)) g_stream[0] = 0;
    if (!ft_child_path("FT_APPLESS", "stream", "ft-appless", g_appless, sizeof g_appless)) g_appless[0] = 0;
    if (!ft_child_path("FT_PEERPANEL", "together", "ft-peerpanel", g_peerpanel, sizeof g_peerpanel)) g_peerpanel[0] = 0;
    for (int i = 0; i < FT_REMOTE_MAX; ++i) g_remotes[i].fd = -1, g_remotes[i].shown = -1;
}

// Every stream ends and none starts again: a remote stays unused, so a restart that was waiting
// (a display given new settings, its old stream not reaped yet) doesn't start one after this.
void ft_remote_shutdown(void) {
    for (int i = 0; i < FT_REMOTE_MAX; ++i) {
        struct remote *r = &g_remotes[i];
        if (r->used) {
            drop(r);  // the panel goes before its textures
        } else {
            stop_stream(r);
            forget_ring(r);
        }
    }
}

bool ft_remote_is(int index) { return find(index) != NULL; }

// The headset is off, or Frametop is paused for a VR game (vr.cpp, remoteaway.h): a display's stream
// doesn't start until that ends. Why, as the start command's error says it; NULL: they start.
static const char *g_hold;
static bool g_hold_game;

// What an app panel hears of it (docs/app-panels.md): its program stops its streams too. Asked
// every tick, so one whose socket was full hears how things stand once it reads again.
static void say_away(struct remote *r) {
    const char *now = g_hold ? g_hold_game ? "away on game" : "away on" : "away off";
    if (!r->away && !g_hold) return;  // a new panel isn't away
    if ((!r->away || strcmp(r->away, now)) && say(r, "%s", now)) r->away = now;
}

void ft_remote_hold(const char *why, bool game) {
    g_hold = why;
    g_hold_game = why && game;
    for (int i = 0; i < FT_REMOTE_MAX; ++i)
        if (g_remotes[i].used && g_remotes[i].attached) say_away(&g_remotes[i]);
}

bool ft_remote_free_size(int index) {
    const struct remote *r = find(index);
    return r && r->attached && r->free_size;
}

void ft_remote_resize(int index, int width, int height) {
    struct remote *r = find(index);
    if (r && r->attached && r->free_size) say(r, "size %d %d", width, height);
}

bool ft_remote_local_shortcuts(int index) {
    const struct remote *r = find(index);
    return r && r->attached && r->local_shortcuts;
}

// One window of a PC's, not its desktop: Vibepollo's ("window:0x...") or KWin Window Stream's ("kwin:{UUID}").
static bool one_window(const struct remote *r) {
    return !strncmp(r->app, "window:", 7) || !strncmp(r->app, "kwin:", 5);
}

bool ft_remote_which(int index, char *out, int size) {
    const struct remote *r = find(index);
    out[0] = 0;
    if (!r || is_peer(r) || one_window(r) || (r->attached && r->local_shortcuts)) return false;
    if (r->attached) snprintf(out, (size_t)size, "app %s %d %s", r->client, r->asks_shortcuts, r->label);
    else snprintf(out, (size_t)size, "computer %s %s", r->client, r->host);
    return true;
}

const char *ft_remote_host(int index) {
    const struct remote *r = find(index);
    return r ? r->host : NULL;
}

const char *ft_remote_app(int index) {
    const struct remote *r = find(index);
    return r ? r->app : NULL;
}

// The remote screen the pointer is on (its index), -1 none. A room's panel hears when the
// pointer has left it ("leave"), because the others in the room see where it points
// (together/local/panelhand.h), and so does an app panel, which draws what's hovered. SteamVR's
// own word for that doesn't always come (a 3D mouse or a gaze that moves on says none), so the
// pointer turning up anywhere else counts too.
static int g_pointer_on = -1;

static void pointer_on(int index) {
    if (g_pointer_on == index) return;
    struct remote *was = find(g_pointer_on);
    if (was && (is_peer(was) || was->attached)) say(was, "leave");
    g_pointer_on = index;
}

void ft_remote_pointer_away(void) { pointer_on(-1); }

void ft_remote_event(const struct ft_event *e) {
    struct remote *r = find(e->screen);
    if (!r) return;
    if (e->type == FT_LEAVE) {
        if (g_pointer_on == r->index) pointer_on(-1);
        return;
    }
    // (a button that names no place isn't where the pointer is: a release goes to the panel it was pressed on)
    if (e->type == FT_MOTION || (e->type == FT_BUTTON && e->x >= 0) || e->type == FT_SCROLL) pointer_on(r->index);
    const int w = r->have_ring ? r->ring[0].width : r->width, h = r->have_ring ? r->ring[0].height : r->height;
    switch (e->type) {
        case FT_MOTION:
            say(r, "move %.1f %.1f", e->x, e->y);
            break;
        case FT_BUTTON: {
            if (e->x >= 0 && e->y >= 0 && e->x < w && e->y < h) say(r, "move %.1f %.1f", e->x, e->y);
            struct remote *by = r;
            const int b = (int)e->button - BTN_LEFT;
            if (b >= 0 && b < 8) {
                if (e->pressed) {
                    g_pressed_on[b] = r->index;
                } else {
                    const int on = g_pressed_on[b];
                    struct remote *p = find(on);
                    if (p && p->fd >= 0) by = p;
                    g_pressed_on[b] = -1;
                    if (on == kGone) return;
                }
            }
            say_press(by, "button", e->button, e->pressed);
            wlr_log(WLR_INFO, "remote %d: button %u %s at %.0f,%.0f%s", r->index + 1, e->button, e->pressed ? "down" : "up",
                    e->x, e->y, by != r ? " (through the stream it went down on)" : "");
            break;
        }
        case FT_SCROLL:
            say(r, "scroll %.3f %.3f", e->dx, e->dy);
            break;
        default:
            break;
    }
}

void ft_remote_key(int index, uint32_t code, bool pressed) {
    struct remote *r = find(index);
    if (r) say_press(r, "key", code, pressed);
}

void ft_remote_focus(int index) {
    struct remote *r = find(index);
    if (r) say(r, "focus");
}

void ft_remote_blur(int index) {
    struct remote *r = find(index);
    if (r) say(r, "blur");
}

void ft_remote_pad(int index, const char *msg) {
    struct remote *r = find(index);
    if (!r) return;
    unsigned b;
    int lt, rt, lx, ly, rx, ry;
    if (strcmp(msg, "pad off") == 0) say(r, "pad off");
    else if (sscanf(msg, "pad %x %d %d %d %d %d %d", &b, &lt, &rt, &lx, &ly, &rx, &ry) == 7)
        say(r, "pad %x %d %d %d %d %d %d", b, lt, rt, lx, ly, rx, ry);
}

// --- input from someone else of a Together room (remote.h)

static struct remote *peer_stream(int index) {
    struct remote *r = find(index);
    return r && !is_peer(r) && r->fd >= 0 ? r : NULL;
}

bool ft_remote_peer_size(int index, int *width, int *height) {
    const struct remote *r = peer_stream(index);
    if (!r) return false;
    *width = r->have_ring ? r->ring[0].width : r->width, *height = r->have_ring ? r->ring[0].height : r->height;
    return true;
}

void ft_remote_peer_event(const struct ft_event *e) {
    struct remote *r = peer_stream(e->screen);
    if (!r) return;
    if (e->type == FT_MOTION || e->type == FT_BUTTON) say(r, "move %.1f %.1f", e->x, e->y);
    if (e->type == FT_BUTTON) {
        say_press(r, "button", e->button, e->pressed);
        wlr_log(WLR_INFO, "remote %d: someone else's button %u %s at %.0f,%.0f", r->index + 1, e->button, e->pressed ? "down" : "up", e->x, e->y);
    } else if (e->type == FT_SCROLL) {
        say(r, "scroll %.3f %.3f", e->dx, e->dy);
    }
}

void ft_remote_peer_key(int index, uint32_t code, bool pressed) {
    struct remote *r = peer_stream(index);
    if (r) say_press(r, "peerkey", code, pressed);
}

bool ft_remote_held(void) {
    for (int b = 0; b < 8; ++b)
        if (g_pressed_on[b] >= 0) return true;
    return false;
}

void ft_remote_tick(void) {
    static const char *const names[] = {"hidden", "view", "focused"};  // enum ft_attention
    const uint32_t t = now_ms();
    for (int i = 0; i < FT_REMOTE_MAX; ++i) {
        struct remote *r = &g_remotes[i];
        if (r->pid > 0 && r->quit_at && (int32_t)(t - r->quit_at) >= FT_REMOTE_QUIT_MS) {
            // It didn't end: what waits on it (host_busy) would wait for good.
            wlr_log(WLR_ERROR, "remote %d: ft-stream (pid %d) didn't end in %.1f s, killing it", r->index + 1, r->pid,
                    FT_REMOTE_QUIT_MS / 1000.0);
            kill(r->pid, SIGKILL);
            r->quit_at = 0;
        }
        // (none starts again while they wait, but a room's panel: ft_remote_hold)
        if (r->used && r->restart_at && (int32_t)(t - r->restart_at) >= 0 && r->pid == 0 && r->fd < 0 &&
            (!g_hold || is_peer(r)) && !host_busy(r) && !start_stream(r))
            schedule_restart(r);
        if (!r->used || r->fd < 0) continue;
        say_released(r);
        say_up(r);
        if (r->attached) say_away(r);
        const enum ft_attention a = ft_vr_screen_attention(r->index);
        if ((int)a == r->attention) continue;
        if (say(r, "attention %s", names[a])) r->attention = (int)a;
    }
}

// A window panel whose window closed on the host ("lost 404 no window 0x..."): the host
// gives a window a new address each time, so that one never comes back. Its panel goes
// instead of asking every 5 minutes; `ft-layout window list` forgets it.
static bool window_gone(const struct remote *r) {
    return !strncmp(r->app, "window:", 7) && !strncmp(r->state, "lost 404 no window 0x", 21);
}

// The panel goes, its textures after it; the remote keeps its pid until the exit is reaped.
static void drop(struct remote *r) {
    stop_stream(r);
    ft_vr_screen_destroy(r->index);
    forget_ring(r);
    for (int b = 0; b < 8; ++b)
        if (g_pressed_on[b] == r->index) g_pressed_on[b] = kGone;
    if (g_pointer_on == r->index) g_pointer_on = -1;
    r->used = false;
    r->restart_at = 0;
}

bool ft_remote_child(pid_t pid, int status) {
    for (int i = 0; i < FT_REMOTE_MAX; ++i) {
        struct remote *r = &g_remotes[i];
        if (r->pid != pid) continue;
        r->pid = 0;
        r->quit_at = 0;
        if (WIFEXITED(status)) wlr_log(WLR_INFO, "remote %d: ft-stream exited (%d)", r->index + 1, WEXITSTATUS(status));
        else wlr_log(WLR_INFO, "remote %d: ft-stream killed (signal %d)", r->index + 1, WTERMSIG(status));
        if (r->fd >= 0) readable(r->fd, 0, r);  // what it said last ("lost 404 ...") is the back-off's
        disconnect(r);
        if (r->used && window_gone(r)) {
            drop(r);
            wlr_log(WLR_INFO, "remote %d: its window closed on the host, the panel goes", r->index + 1);
        } else if (r->used && !r->restart_at) {
            schedule_restart(r);
        }
        return true;
    }
    return false;
}

// Names, addresses and app ids go to ft-stream's command line: letters, digits and a few
// marks only (a display's device id is {GUID}).
static bool plain(const char *s, const char *extra) {
    if (!*s) return false;
    for (; *s; ++s)
        if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || strchr(extra, *s)))
            return false;
    return true;
}

bool ft_remote_command(const char *cmd, char *reply, int size) {
    if (strcmp(cmd, "remotes") == 0) {
        int n = 0;
        for (int i = 0; i < FT_REMOTE_MAX; ++i) n += g_remotes[i].used;
        int at = snprintf(reply, size, "ok %d", n);
        for (int i = 0; i < FT_REMOTE_MAX && at < size; ++i) {
            const struct remote *r = &g_remotes[i];
            if (!r->used) continue;
            char state[32] = "-";  // (an app panel can say a state with no word in it)
            sscanf(r->state, " %31[A-Za-z0-9_-]", state);
            at += snprintf(reply + at, size - at, " %d:%s:%s:%dx%d", r->index + 1, r->client, state,
                           r->have_ring ? r->ring[0].width : r->width, r->have_ring ? r->ring[0].height : r->height);
        }
        return true;
    }
    int number;
    char word[16];
    if (sscanf(cmd, "remote %d %15s", &number, word) != 2) return false;
    const int index = number - 1;
    struct remote *r = find(index);
    if (!r && (number < FT_REMOTE_FIRST || number >= FT_REMOTE_FIRST + FT_REMOTE_MAX)) {
        snprintf(reply, size, "error remote screens are %d to %d", FT_REMOTE_FIRST, FT_REMOTE_FIRST + FT_REMOTE_MAX - 1);
        return true;
    }
    if (strcmp(word, "stop") == 0) {
        if (!r) return snprintf(reply, size, "error no remote screen %d", number), true;
        if (r->attached) return snprintf(reply, size, "error remote %d is an app panel (%s)", number, r->app), true;
        drop(r);
        wlr_log(WLR_INFO, "remote %d: stopped", number);
        return snprintf(reply, size, "ok"), true;
    }
    if (strcmp(word, "info") == 0) {
        // Its stream's whole state ("lost can't connect"), for Remote Displays.
        if (!r) return snprintf(reply, size, "error no remote screen %d", number), true;
        return snprintf(reply, size, "ok %s", r->state), true;
    }
    if (strcmp(word, "scale") == 0) {
        double scale;
        char *end;
        const char *at = strstr(cmd, " scale") + 6;
        scale = strtod(at, &end);
        int w = 0, h = 0, used = 0;
        const char *rest = end;
        if (sscanf(rest, " %dx%d%n", &w, &h, &used) == 2 && w > 0 && h > 0) rest += used;
        const bool answer = strcmp(rest, " answer") == 0;
        if (end == at || (*rest && !answer) || !(scale >= 0 && scale <= 4))
            return snprintf(reply, size, "error remote <N> scale <0 to 4> [<W>x<H>] [answer]"), true;
        if (!r) return snprintf(reply, size, "error no remote screen %d", number), true;
        ft_vr_remote_scale(index, scale, w, h, answer);
        return snprintf(reply, size, "ok"), true;
    }
    const bool peer = strcmp(word, "peer") == 0;
    if (strcmp(word, "start") != 0 && !peer) return snprintf(reply, size, "error remote <N> start|peer|stop|info|scale"), true;
    if (!g_vr) return snprintf(reply, size, "error no SteamVR (--no-vr)"), true;
    // (a room's panel still starts: the others in the room go on, and it carries no PC's sound)
    if (g_hold && !peer) return snprintf(reply, size, "error %s", g_hold), true;
    struct remote c = {0};
    int label_at = 0, panel = -1;
    bool restored = false;  // its panel is back where it was before a stop (vr.cpp, Parked)
    if (peer) {
        if (sscanf(cmd, "remote %*d peer %d %dx%d %lf %n", &panel, &c.width, &c.height, &c.metres, &label_at) != 4 ||
            panel < 0 || panel > 255)
            return snprintf(reply, size, "error remote <N> peer <panel> <W>x<H> <metres> [label]"), true;
        snprintf(c.client, sizeof c.client, "peer-%d", panel);
        snprintf(c.app, sizeof c.app, "peer:%d", panel);
    } else if (sscanf(cmd, "remote %*d start %63s %63s %191s %dx%d %d %d %lf %n", c.client, c.host, c.app, &c.width,
                      &c.height, &c.fps, &c.bitrate, &c.metres, &label_at) != 8) {
        return snprintf(reply, size, "error remote <N> start <client> <host> <app> <W>x<H> <fps> <kbit/s> <metres> [key=APP] [label]"), true;
    } else if (!plain(c.client, "._-") || !plain(c.host, ".:-") || !plain(c.app, strncmp(c.app, "apple:", 6) ? "{}._:-" : "{}._:@-") || !strncmp(c.app, "peer:", 5)) {
        return snprintf(reply, size, "error client, host or app has other characters"), true;
    }
    const bool apple = !strncmp(c.app, "apple:", 6);
    const bool rate = peer || (c.fps >= 1 && c.fps <= 240 && c.bitrate >= 0 && c.bitrate <= 500000);   // a room's panel has its sender's
    if (c.width < 64 || c.height < 64 || c.width > 8192 || c.height > 8192 || !rate || !(c.metres >= 0.15 && c.metres <= 20))
        return snprintf(reply, size, "error size, fps, bitrate or width out of range"), true;
    if (!peer && label_at && !strncmp(cmd + label_at, "key=", 4)) {   // a PC window's app: its tile memory's key
        const char *k = cmd + label_at + 4;
        const int n = (int)strcspn(k, " ");
        char app[64] = "";
        if (n < (int)sizeof app) memcpy(app, k, (size_t)n), app[n] = 0;
        if (plain(app, "._-")) snprintf(c.key, sizeof c.key, "app:%s", app);
        label_at += 4 + n;
        while (cmd[label_at] == ' ') ++label_at;
    }
    snprintf(c.label, sizeof c.label, "%s", label_at && cmd[label_at] ? cmd + label_at : c.client);
    if (r && r->attached) return snprintf(reply, size, "error remote %d is an app panel (%s)", number, r->app), true;
    const bool same = r && !strcmp(r->client, c.client) && !strcmp(r->host, c.host) && !strcmp(r->app, c.app) &&
                      r->width == c.width && r->height == c.height && r->fps == c.fps && r->bitrate == c.bitrate;
    if (same) return snprintf(reply, size, "ok running"), true;
    if (!r) {
        for (int i = 0; i < FT_REMOTE_MAX && !r; ++i)
            if (!g_remotes[i].used && g_remotes[i].pid == 0) r = &g_remotes[i];
        if (!r) return snprintf(reply, size, "error too many remote screens"), true;
        if (!ft_vr_remote_create(index, c.label, c.metres, &restored))
            return snprintf(reply, size, "error SteamVR made no panel (too many overlays?)"), true;
        *r = (struct remote){.used = true, .index = index, .fd = -1, .shown = -1, .attention = -1};
    } else {
        stop_stream(r);  // new settings: it starts over once the old one has gone
    }
    memcpy(r->client, c.client, sizeof r->client);
    memcpy(r->host, c.host, sizeof r->host);
    memcpy(r->app, c.app, sizeof r->app);
    memcpy(r->label, c.label, sizeof r->label);
    memcpy(r->key, c.key, sizeof r->key);
    ft_vr_remote_named(index, r->host, *r->key ? r->key : r->app);   // (a new slot, or new settings on this one)
    r->width = c.width, r->height = c.height, r->fps = c.fps, r->bitrate = c.bitrate, r->metres = c.metres;
    if (peer && !*g_peerpanel) return snprintf(reply, size, "error no ft-peerpanel (together/build, or $FT_PEERPANEL)"), true;
    if (apple && !*g_appless) return snprintf(reply, size, "error no ft-appless next to ft-screens (or $FT_APPLESS)"), true;
    if (!peer && !apple && !*g_stream) return snprintf(reply, size, "error no ft-stream next to ft-screens (or $FT_STREAM)"), true;
    char log[PATH_MAX];
    log_path(r, log, sizeof log);
    const int f = open(log, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);  // a fresh log
    if (f >= 0) close(f);
    // ft_remote_tick starts it: when its host is free, and once an old stream's exit is reaped
    // (its own, or another slot's for this display: host_busy).
    r->restart_at = now_ms() | 1;
    snprintf(r->state, sizeof r->state, "queued");
    return snprintf(reply, size, restored ? "ok restored" : "ok"), true;
}

// An app panel (apppanels.c, docs/app-panels.md): a program that runs by itself connected to
// @ft_panels and named its panel. It gets the first free number from FT_APP_PANEL_FIRST, and from
// then on speaks ft-stream's words on `fd`, which is the remote's now. The answer "ok <N>" goes
// first, then "modifiers".
int ft_remote_attach(const char *app, const char *key, int width, int height, double metres, const char *label,
                     int fd, char *why, int size) {
    if (!g_vr) return snprintf(why, size, "no SteamVR"), -1;
    if (width < 64 || height < 64 || width > 8192 || height > 8192 || !(metres >= 0.15 && metres <= 20))
        return snprintf(why, size, "size or width out of range"), -1;
    char name[sizeof ((struct remote *)0)->key];  // the tile memory's name: fits both app and key
    if (snprintf(name, sizeof name, "app:%s/%s", app, key) >= (int)sizeof name)
        return snprintf(why, size, "app and key too long together"), -1;
    struct remote *slot = NULL;
    for (int i = 0; i < FT_REMOTE_MAX; ++i) {
        const struct remote *o = &g_remotes[i];
        if (o->used && o->attached && !strcmp(o->app, name)) return snprintf(why, size, "%s is open already", name), -1;
        if (!slot && !o->used && o->pid == 0 && o->fd < 0) slot = &g_remotes[i];
    }
    int index = -1;
    for (int k = 0; k < FT_REMOTE_MAX && index < 0; ++k)   // (no more panels than slots)
        if (!find(FT_APP_PANEL_FIRST - 1 + k)) index = FT_APP_PANEL_FIRST - 1 + k;
    if (!slot || index < 0) return snprintf(why, size, "too many remote screens"), -1;
    bool restored = false;
    if (!ft_vr_remote_create(index, label, metres, &restored))
        return snprintf(why, size, "SteamVR made no panel (too many overlays?)"), -1;
    struct remote *r = slot;
    *r = (struct remote){.used = true, .attached = true, .index = index, .fd = fd, .shown = -1, .attention = -1,
                         .width = width, .height = height, .metres = metres};
    snprintf(r->client, sizeof r->client, "%s", app);
    snprintf(r->app, sizeof r->app, "%s", name);
    snprintf(r->label, sizeof r->label, "%s", label);
    memcpy(r->key, name, sizeof r->key);
    snprintf(r->state, sizeof r->state, "connecting");
    ft_vr_remote_named(index, "", r->key);
    r->source = wl_event_loop_add_fd(g_loop, r->fd, WL_EVENT_READABLE, readable, r);
    say(r, "ok %d", index + 1);
    say_modifiers(r);
    say_away(r);
    wlr_log(WLR_INFO, "remote %d: app panel %s (%dx%d, %.2f m)%s", index + 1, name, width, height, metres,
            restored ? ", back where it was" : "");
    return index + 1;
}
