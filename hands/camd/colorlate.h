/*
 * colorlate - colour cameras ft-camd didn't attach when it started, and when to start again for
 * them.
 *
 * ft-camd attaches the Arcturus colour cameras only if XRService (or the app that took them from
 * it) has them open when it looks (camstart.h), and only if a reader could ask for them
 * (HANDS_VIEW_COLOR). Three ways that missed them, and left the camera hands grey with the colour switch on:
 *   - after a SteamVR restart XRService opens the colour cameras some seconds after the tracking
 *     ones (2026-12-08 20:25: ft-camd started at :09, the colour cameras came at :12);
 *   - at a SteamVR restart it can also look between XRService opening their nodes and giving them
 *     their buffers (2026-12-09 22:12:01: left out, and its buffers came a second later);
 *   - HANDS_VIEW_COLOR switched on (Frametop Settings' Hands page) while ft-camd ran without them.
 * ft-camd can't attach a camera itself once set up (its privileges are gone), so it exits and
 * systemd starts it on them (frametop-camd.service: Restart=always).
 *
 * A colour camera that starts streaming shows up as v4l2_dqbuf samples from a node ft-camd hasn't
 * attached; each such node is asked its format once (colorlate_is_color). The eye cameras stream
 * on nodes of their own too, which is why the format is asked rather than any unknown node taken.
 *
 * The tracepoint hears every process, and an app that takes the colour cameras from XRService
 * (Arcturus Camera Control, for its own colour Room View) streams them itself, into buffers it
 * queues just as XRService does. ft-camd borrows those the same way (xr_color_holder). Starting
 * again for frames it couldn't attach looped, a few seconds without hands each time, for as long
 * as Room View was on (user report, 2026-12-11), so a node another process streams counts only
 * when ft-camd can see that process's buffers (colorlate_frame records who dequeued it; camd.c
 * answers), and only once per look: one that was there when ft-camd started and still wasn't
 * attached isn't tried again (colorlate_restart).
 *
 * Standard C only; the node questions are ft-camd's (camd.c).
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include <linux/videodev2.h>

#define COLORLATE_MINORS 256

/* Whether a reader could ask for the colour cameras: ft-handview drawing a hand from them
 * (HANDS_VIEW_COLOR other than 0; unset is on), as ft-camd reads it at start. Hand tracking never
 * does: it uses the mono cameras alone. */
static inline bool colorlate_wanted(const char *view_setting)
{
    return strcmp(view_setting, "0") != 0;
}

/* A node's format is an Arcturus colour camera's: NV12 and wider than any tracking camera (the
 * colour sensors are 2464 wide; the side pair through the ISP is NV12 too, at 1056). */
static inline bool colorlate_is_color(uint32_t pixfmt, unsigned width)
{
    return pixfmt == V4L2_PIX_FMT_NV12 && width >= 2000;
}

typedef enum { COLORLATE_UNASKED, COLORLATE_ASK, COLORLATE_COLOR, COLORLATE_OTHER } colorlate_node_t;

typedef struct {
    bool     allowed;       /* --with-color                                                  */
    bool     wanted_start;  /* a reader could ask for them at start (colorlate_wanted)        */
    bool     wanted_now;    /* ... as the settings say now                                    */
    bool     xr_had_color;  /* XRService had colour cameras open when ft-camd looked          */
    bool     other_had_color; /* ... or another app had them, its buffers in sight (xr_color_holder) */
    bool     changed;       /* ... and one of them has other buffers now than it had then     */
    bool     attached;      /* ft-camd attached at least one                                  */
    uint8_t  node[COLORLATE_MINORS];  /* colorlate_node_t, by minor                            */
    int32_t  pid[COLORLATE_MINORS];   /* the process that dequeued it when it was last asked    */
} colorlate_t;

/* A frame from a node ft-camd hasn't attached, dequeued by pid: ask its format, and whose it is,
 * once (colorlate_pending); again when a node answered no is dequeued by another process (one that
 * couldn't be borrowed from gave the camera back to XRService, or to one that can). */
static inline void colorlate_frame(colorlate_t *s, int64_t minor, int32_t pid)
{
    if (minor < 0 || minor >= COLORLATE_MINORS)
        return;
    if (s->node[minor] == COLORLATE_UNASKED || (s->node[minor] == COLORLATE_OTHER && s->pid[minor] != pid))
        s->node[minor] = COLORLATE_ASK, s->pid[minor] = pid;
}

/* The next node to ask about, or -1. Its answer goes in with colorlate_answer. */
static inline int colorlate_pending(const colorlate_t *s)
{
    for (int m = 0; m < COLORLATE_MINORS; m++)
        if (s->node[m] == COLORLATE_ASK)
            return m;
    return -1;
}

static inline void colorlate_answer(colorlate_t *s, int minor, bool color)
{
    if (minor >= 0 && minor < COLORLATE_MINORS)
        s->node[minor] = color ? COLORLATE_COLOR : COLORLATE_OTHER;
}

/*
 * Whether to exit so the next ft-camd attaches the colour cameras: they're wanted now, none is
 * attached, and one streams on a node of its own. Not when they were wanted from the start and
 * XRService (or another app) had them then: ft-camd tried and couldn't map their buffers
 * (setup_camera), and would only fail the same way again, every few seconds. Unless one has other
 * buffers now than when ft-camd looked: it looked before XRService had set them up.
 */
static inline bool colorlate_restart(const colorlate_t *s)
{
    if (!s->allowed || !s->wanted_now || s->attached)
        return false;
    if (s->wanted_start && (s->xr_had_color || s->other_had_color) && !s->changed)
        return false;
    for (int m = 0; m < COLORLATE_MINORS; m++)
        if (s->node[m] == COLORLATE_COLOR)
            return true;
    return false;
}
