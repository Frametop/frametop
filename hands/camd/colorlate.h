/*
 * colorlate - colour cameras ft-camd didn't attach when it started, and when to start again for
 * them.
 *
 * ft-camd attaches the Arcturus colour cameras only if XRService has them open when it looks
 * (camstart.h), and only if a reader could ask for them (HANDS_CAMERAS, HANDS_VIEW_COLOR). Two
 * ways that missed them, and left the camera hands grey with the colour switch on:
 *   - after a SteamVR restart XRService opens the colour cameras some seconds after the tracking
 *     ones (2026-12-08 20:25: ft-camd started at :09, the colour cameras came at :12);
 *   - HANDS_VIEW_COLOR switched on (Frametop Settings' Hands page) while ft-camd ran without them.
 * ft-camd can't attach a camera itself once set up (its privileges are gone), so it exits and
 * systemd starts it on them (frametop-camd.service: Restart=always).
 *
 * A colour camera that starts streaming shows up as v4l2_dqbuf samples from a node ft-camd hasn't
 * attached; each such node is asked its format once (colorlate_is_color). The eye cameras stream
 * on nodes of their own too, which is why the format is asked rather than any unknown node taken.
 *
 * Standard C only; the node questions are ft-camd's (camd.c).
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include <linux/videodev2.h>

#define COLORLATE_MINORS 256

/* Whether a reader could ask for the colour cameras: ft-hands tracking with them (HANDS_CAMERAS
 * other than mono or unset) or ft-handview drawing a hand from them (HANDS_VIEW_COLOR other than 0
 * or unset), as ft-camd reads the two at start. */
static inline bool colorlate_wanted(const char *cams_setting, const char *view_setting)
{
    bool cams_mono = !cams_setting[0] || !strcmp(cams_setting, "mono");
    bool view_grey = !view_setting[0] || !strcmp(view_setting, "0");
    return !(cams_mono && view_grey);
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
    bool     attached;      /* ft-camd attached at least one                                  */
    uint8_t  node[COLORLATE_MINORS];  /* colorlate_node_t, by minor                            */
} colorlate_t;

/* A frame from a node ft-camd hasn't attached: ask its format once (colorlate_pending). */
static inline void colorlate_frame(colorlate_t *s, int64_t minor)
{
    if (minor >= 0 && minor < COLORLATE_MINORS && s->node[minor] == COLORLATE_UNASKED)
        s->node[minor] = COLORLATE_ASK;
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
 * XRService had them then: ft-camd tried and couldn't map their buffers (setup_camera), and would
 * only fail the same way again, every few seconds.
 */
static inline bool colorlate_restart(const colorlate_t *s)
{
    if (!s->allowed || !s->wanted_now || s->attached)
        return false;
    if (s->wanted_start && s->xr_had_color)
        return false;
    for (int m = 0; m < COLORLATE_MINORS; m++)
        if (s->node[m] == COLORLATE_COLOR)
            return true;
    return false;
}
