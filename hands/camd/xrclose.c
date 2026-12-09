/* See xrclose.h. */
#define _GNU_SOURCE

#include "xrclose.h"

#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <sys/inotify.h>
#include <time.h>
#include <unistd.h>

bool xrclose_open(xrclose_t *w, pid_t pid, const char *const *paths, int n, const char *proc)
{
    memset(w, 0, sizeof *w);
    w->pid = pid;
    snprintf(w->proc, sizeof w->proc, "%s", proc ? proc : "/proc");
    w->fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (w->fd < 0)
        return false;
    for (int i = 0; i < n && w->n < XRCLOSE_MAX; i++) {
        int wd = inotify_add_watch(w->fd, paths[i], IN_CLOSE_WRITE | IN_CLOSE_NOWRITE);
        if (wd < 0)
            continue;
        w->wd[w->n] = wd;
        snprintf(w->path[w->n], sizeof w->path[0], "%s", paths[i]);
        w->n++;
    }
    return true;
}

void xrclose_spare(xrclose_t *w, const char *path)
{
    for (int i = 0; i < w->n; i++)
        if (!strcmp(w->path[i], path))
            w->spare[i] = true;
}

bool xrclose_holds(const char *proc, pid_t pid, const char *path)
{
    char dir[96], link[PATH_MAX], target[PATH_MAX];
    snprintf(dir, sizeof dir, "%s/%d/fd", proc, (int)pid);
    DIR *d = opendir(dir);
    if (!d)
        return true;    /* can't tell: keep going (its exit is caught anyway) */
    bool held = false;
    struct dirent *e;
    while (!held && (e = readdir(d))) {
        if (e->d_name[0] == '.')
            continue;
        snprintf(link, sizeof link, "%s/%s", dir, e->d_name);
        ssize_t len = readlink(link, target, sizeof target - 1);
        if (len <= 0)
            continue;
        target[len] = 0;
        held = !strcmp(target, path);
    }
    closedir(d);
    return held;
}

const char *xrclose_check(xrclose_t *w)
{
    if (w->fd < 0)
        return NULL;
    bool closed[XRCLOSE_MAX] = { false };
    char buf[4096] __attribute__((aligned(__alignof__(struct inotify_event))));
    for (;;) {
        ssize_t len = read(w->fd, buf, sizeof buf);
        if (len <= 0)
            break;
        for (char *p = buf; p < buf + len;) {
            const struct inotify_event *ev = (const struct inotify_event *)p;
            for (int i = 0; i < w->n; i++)
                if (ev->wd == w->wd[i])
                    closed[i] = true;
            p += sizeof *ev + ev->len;
        }
    }
    for (int i = 0; i < w->n; i++)
        if (closed[i] && !xrclose_holds(w->proc, w->pid, w->path[i]))
            return w->path[i];
    return NULL;
}

static bool alive(const xrclose_t *w)
{
    char dir[96];
    snprintf(dir, sizeof dir, "%s/%d", w->proc, (int)w->pid);
    return access(dir, F_OK) == 0;
}

xrclose_settle_t xrclose_settle(const xrclose_t *w, int settle_ms, int max_ms, int step_ms,
                                const volatile sig_atomic_t *quit)
{
    int held_for = 0;
    for (int waited = 0; waited <= max_ms; waited += step_ms) {
        if (quit && *quit)
            return XRCLOSE_STOPPED;
        if (!alive(w))
            return XRCLOSE_GONE;
        bool all = true;
        for (int i = 0; i < w->n && all; i++)
            all = w->spare[i] || xrclose_holds(w->proc, w->pid, w->path[i]);
        held_for = all ? held_for + step_ms : 0;
        if (held_for > settle_ms)
            return XRCLOSE_SETTLED;
        struct timespec ts = { step_ms / 1000, (long)(step_ms % 1000) * 1000000L };
        nanosleep(&ts, NULL);
    }
    return XRCLOSE_TIMEOUT;
}

void xrclose_close(xrclose_t *w)
{
    if (w->fd >= 0)
        close(w->fd);
    w->fd = -1;
    w->n = 0;
}
