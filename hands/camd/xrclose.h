/*
 * Telling the moment XRService closes a camera's node (xrclose.c): so ft-camd lets go of the
 * buffers it borrowed from XRService at once, rather than when XRService exits.
 *
 * XRService closes and opens its cameras again whenever the colour module is plugged in or
 * unplugged (or another app takes the colour cameras). Twice (2026-12-07 21:23 and 12-08 17:20),
 * unplugging the module with ft-camd attached ended with XRService unable to reset its camera
 * links ("Failed to disable link during reset: Device or resource busy"), aborting at
 * VIDIOC_STREAMON ("Link has been severed"), and every XRService after it doing the same until
 * the headset restarted. The unplugs with no ft-camd attached went fine. ft-camd still held
 * XRService's buffers then: it only noticed XRService's exit, a few seconds later. The link
 * reset comes some 75 ms after XRService closes its cameras, so the watch has to be prompt.
 *
 * An inotify watch on each node reports every close of it (XRService's, ft-camd's own short
 * questions, any other reader's); a close counts as XRService's when XRService no longer holds
 * the node (/proc/PID/fd, readable as the same user without privileges).
 */
#pragma once

#include <signal.h>
#include <stdbool.h>
#include <sys/types.h>

#define XRCLOSE_MAX 16

typedef struct {
    int   fd;                           /* the inotify descriptor (-1: none) */
    int   n;
    int   wd[XRCLOSE_MAX];
    char  path[XRCLOSE_MAX][64];
    bool  spare[XRCLOSE_MAX];           /* not waited for by xrclose_settle (xrclose_spare) */
    pid_t pid;
    char  proc[64];                     /* "/proc" (tests: a made-up one) */
} xrclose_t;

/* Watches the n nodes XRService (pid) has open. False (and errno) if inotify can't. */
bool xrclose_open(xrclose_t *w, pid_t pid, const char *const *paths, int n, const char *proc);

/* Reads the closes reported so far (never blocks). The node XRService has let go of, or NULL. */
const char *xrclose_check(xrclose_t *w);

/*
 * After a close: waits, touching no node, until XRService holds every watched node again and
 * has held them all for settle_ms, polling every step_ms. ft-camd starting on the cameras while
 * XRService is still opening them guessed which buffer was which camera's ("bound by open
 * order", 2026-12-08 17:36:52), and a restart with ft-camd attached came back with the upper
 * pair out of step 8 times in 23 against 0 in 7 without (10315c07's log count).
 */
typedef enum { XRCLOSE_SETTLED, XRCLOSE_GONE, XRCLOSE_TIMEOUT, XRCLOSE_STOPPED } xrclose_settle_t;
/*
 * A watched node the settle doesn't wait for. The colour cameras: when another app (Arcturus
 * Vision Camera's Camera Control) takes them, XRService closes everything, opens the mono
 * cameras again at once and leaves the colour ones to that app, so a wait on all of them ran
 * the full 30 s every switch with hand tracking off (2026-12-09 12:58:11-12:58:43). Their
 * return is caught after the restart (camd.c color_came).
 */
void xrclose_spare(xrclose_t *w, const char *path);

/* QUIT (may be NULL): the wait ends at once, XRCLOSE_STOPPED, when it is set (SIGTERM: systemd
 * stopping ft-camd waits only 5 s before it kills it). */
xrclose_settle_t xrclose_settle(const xrclose_t *w, int settle_ms, int max_ms, int step_ms,
                                const volatile sig_atomic_t *quit);

/* Whether pid holds path open, by its descriptors in proc. */
bool xrclose_holds(const char *proc, pid_t pid, const char *path);

void xrclose_close(xrclose_t *w);
