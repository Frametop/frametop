// App panels (docs/app-panels.md): programs that run by themselves show panels of their own.
// They connect to the abstract SOCK_SEQPACKET socket @ft_panels, one connection per panel, and
// the first message names it:
//
//   panel <app> <key> <W>x<H> <metres> [label]
//
// Only this user's programs are let in (SO_PEERCRED). A good one becomes a remote screen
// (remote.c's ft_remote_attach), which answers "ok <N>" and speaks ft-stream's words on the
// connection from then on; a bad one gets "no <why>" and is closed. A connection that says
// nothing for 5 s is closed too.
#define _GNU_SOURCE
#include "apppanels.h"

#include <stddef.h>
#include "remote.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#define WLR_USE_UNSTABLE
#include <wlr/util/log.h>

#define WAITING_MAX 8
#ifndef HELLO_MS
#define HELLO_MS 5000
#endif

struct waiting {
    int fd;
    struct wl_event_source *source;
    struct timespec since;
};

static struct wl_event_loop *g_loop;
static int g_listen = -1;
static struct wl_event_source *g_listen_source;
static struct waiting g_waiting[WAITING_MAX];

static void forget(struct waiting *w, bool close_it) {
    if (w->source) wl_event_source_remove(w->source);
    if (close_it && w->fd >= 0) close(w->fd);
    *w = (struct waiting){.fd = -1};
}

static void refuse(struct waiting *w, const char *why) {
    char msg[200];
    const int n = snprintf(msg, sizeof msg, "no %s", why);
    send(w->fd, msg, (size_t)n, MSG_NOSIGNAL | MSG_DONTWAIT);
    wlr_log(WLR_INFO, "app panels: refused a panel: %s", why);
    forget(w, true);
}

// An app's id and a panel's key: letters, digits, '.', '_' and '-'.
static bool word_ok(const char *s) {
    if (!*s) return false;
    for (; *s; ++s)
        if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || strchr("._-", *s)))
            return false;
    return true;
}

// The label is shown on the panel's bar: printable, no control characters.
static void clean_label(char *s) {
    for (; *s; ++s)
        if ((unsigned char)*s < 0x20 || *s == 0x7f) *s = ' ';
}

static int hello(int fd, uint32_t mask, void *data) {
    struct waiting *w = data;
    char buf[400];
    const ssize_t n = recv(fd, buf, sizeof buf - 1, MSG_DONTWAIT);
    if (n < 0 && (errno == EAGAIN || errno == EINTR)) return 0;
    if (n <= 0) {
        forget(w, true);
        return 0;
    }
    buf[n] = 0;
    char app[48], key[48];
    int width, height, label_at = 0;
    double metres;
    if (sscanf(buf, "panel %47s %47s %dx%d %lf %n", app, key, &width, &height, &metres, &label_at) != 5) {
        refuse(w, "the first message is: panel <app> <key> <W>x<H> <metres> [label]");
        return 0;
    }
    if (!word_ok(app) || !word_ok(key)) {
        refuse(w, "app and key take letters, digits, '.', '_' and '-'");
        return 0;
    }
    char label[96];
    snprintf(label, sizeof label, "%s", label_at && buf[label_at] ? buf + label_at : key);
    clean_label(label);
    char why[160];
    if (ft_remote_attach(app, key, width, height, metres, label, fd, why, sizeof why) < 0) {
        refuse(w, why);
        return 0;
    }
    forget(w, false);  // the connection is the remote screen's now
    return 0;
}

static int accept_one(int fd, uint32_t mask, void *data) {
    for (;;) {
        const int c = accept4(fd, NULL, NULL, SOCK_CLOEXEC | SOCK_NONBLOCK);
        if (c < 0) return 0;
        struct ucred cred;
        socklen_t len = sizeof cred;
        if (getsockopt(c, SOL_SOCKET, SO_PEERCRED, &cred, &len) != 0 || cred.uid != getuid()) {
            close(c);
            continue;
        }
        struct waiting *w = NULL;
        for (int i = 0; i < WAITING_MAX && !w; ++i)
            if (g_waiting[i].fd < 0) w = &g_waiting[i];
        if (!w) {
            close(c);
            continue;
        }
        *w = (struct waiting){.fd = c};
        clock_gettime(CLOCK_MONOTONIC, &w->since);
        w->source = wl_event_loop_add_fd(g_loop, c, WL_EVENT_READABLE, hello, w);
    }
}

void ft_apppanels_init(struct wl_event_loop *loop, const char *name) {
    g_loop = loop;
    for (int i = 0; i < WAITING_MAX; ++i) g_waiting[i].fd = -1;
    struct sockaddr_un a = {.sun_family = AF_UNIX};
    const size_t n = strlen(name);
    if (n + 1 >= sizeof a.sun_path) return;
    memcpy(a.sun_path + 1, name, n);  // abstract: a leading NUL
    g_listen = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (g_listen < 0 || bind(g_listen, (struct sockaddr *)&a, (socklen_t)(offsetof(struct sockaddr_un, sun_path) + 1 + n)) != 0 ||
        listen(g_listen, WAITING_MAX) != 0) {
        wlr_log(WLR_ERROR, "app panels: can't listen on @%s: %s", name, strerror(errno));
        if (g_listen >= 0) close(g_listen);
        g_listen = -1;
        return;
    }
    g_listen_source = wl_event_loop_add_fd(loop, g_listen, WL_EVENT_READABLE, accept_one, NULL);
    wlr_log(WLR_INFO, "app panels: listening on @%s", name);
}

void ft_apppanels_tick(void) {
    if (!g_loop) return;  // no SteamVR: never set up, and the slots' fds are all 0
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    for (int i = 0; i < WAITING_MAX; ++i) {
        struct waiting *w = &g_waiting[i];
        if (w->fd < 0) continue;
        const long ms = (now.tv_sec - w->since.tv_sec) * 1000 + (now.tv_nsec - w->since.tv_nsec) / 1000000;
        if (ms > HELLO_MS) refuse(w, "the panel message didn't come in time");
    }
}

void ft_apppanels_shutdown(void) {
    if (!g_loop) return;
    for (int i = 0; i < WAITING_MAX; ++i)
        if (g_waiting[i].fd >= 0) forget(&g_waiting[i], true);
    if (g_listen_source) wl_event_source_remove(g_listen_source);
    g_listen_source = NULL;
    if (g_listen >= 0) close(g_listen);
    g_listen = -1;
}
