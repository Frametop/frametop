/*
 * colorpic - the Arcturus colour cameras' pictures, as ft-camd publishes them.
 *
 * XRService's buffer for a colour camera is 8-bit NV12, `pitch` bytes a row: `height` rows
 * of Y, then height/2 rows of Cb,Cr pairs (measured 2026-11-28, camrec/README.md: 2464 x
 * 2464, pitch 3328). ft-camd read it as 10-bit packed until 2026-12-08, which came out as
 * the same picture squeezed to four fifths of its width.
 *
 * What a buffer holds depends on SteamVR's 2x2 binning (camrec/camsize.py). Off, the whole
 * picture. On (how the camera module's installer leaves it), a half-size picture in the top
 * left quarter of the Y rows, and the rest of the buffer as it was. colorpic_look tells
 * which from what changes between a buffer's pictures, as camrec/grab/whole.h does: a
 * camera's noise changes every byte of a live picture.
 *
 * SteamVR switches the binning by itself while running (no binning keys in its settings: its
 * automatic control), so a camera's pictures go from whole to half-size and back. A half-size
 * picture taken for a whole one is the live quarter shrunk into a corner and, round it, the
 * last whole picture each of the 16 buffers held: the camera hands played the last half second
 * over and over (user, 2026-12-09: "it basically plays a replay that loops"). Until then the
 * switch to half-size waited for 32 pictures in a row to say so (four places outside the
 * quarter could all happen to stay put in a whole one). Now twenty places are watched, which a
 * live whole picture never leaves all alone, so two pictures in a row decide it, and a picture
 * that changed in the quarter alone while they're still taken for whole is left out
 * (colorpic_t.doubt), never copied with the stale rows round it.
 *
 * Where a half-size picture's Cb,Cr rows are hasn't been measured (2026-12-08): after the
 * whole Y rows, where a whole picture's are, or straight after its own. colorpic_look
 * watches both places, and the one that changes while the other stays is it. Until that's
 * known a half-size picture is published grey.
 *
 * Either way the ring gets NV12 (FH_FMT_NV12) at 1/scale of the sensor's size.
 *
 * No ft-camd state here: tests/colorpic_test.c runs it on made-up buffers.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#if defined(__aarch64__)
#include <arm_neon.h>
#define COLORPIC_NEON 1
#endif

#define COLORPIC_MAX_INDEX  32
#define COLORPIC_HALF_AFTER 2   /* pictures in a row changing in the quarter alone */
#define COLORPIC_REST       20  /* places watched outside the quarter */
#define COLORPIC_UV_VOTES   8   /* pictures that changed in one place for the Cb,Cr rows and not the other   */

enum { COLORPIC_UNKNOWN, COLORPIC_WHOLE, COLORPIC_HALF };
enum { COLORPIC_UV_UNKNOWN, COLORPIC_UV_WHOLE, COLORPIC_UV_OWN };   /* after the whole Y rows, or its own */

typedef struct {
    unsigned width, height, pitch;      /* the buffer's Y rows                                */
    size_t   rest[COLORPIC_REST], quarter[4]; /* places outside and inside the top left quarter */
    size_t   uv_whole[2], uv_own[2];    /* places in each candidate for a half picture's Cb,Cr */
    struct {
        bool     have;
        uint64_t rest[COLORPIC_REST], quarter[4], uv_whole[2], uv_own[2];
    } seen[COLORPIC_MAX_INDEX];
    int      kind;                      /* COLORPIC_*                                         */
    int      uv;                        /* COLORPIC_UV_*, for a half-size picture             */
    int      quarter_only;              /* pictures in a row that changed in the quarter alone */
    bool     changed;                   /* the last picture looked at differed from the one   */
                                        /* its buffer held before (or was its first)          */
    bool     doubt;                     /* ...in the quarter alone, while the pictures are    */
                                        /* still taken for whole: not to be copied            */
    unsigned switches;                  /* times the kind changed once known                  */
    int      votes_whole, votes_own;
} colorpic_t;

/* The half-size picture's Cb,Cr rows start here if they follow its own Y rows. */
static inline size_t colorpic_own_uv(const colorpic_t *p)
{
    return (size_t)(p->height / 2) * p->pitch;
}

static inline void colorpic_init(colorpic_t *p, unsigned width, unsigned height, unsigned pitch)
{
    memset(p, 0, sizeof(*p));
    p->width = width, p->height = height, p->pitch = pitch;

    /* outside the quarter, and outside the rows a half picture's own Cb,Cr would take: the
     * right half's columns down every eighth of the rows, and the bottom eighths' left half */
    int n = 0;
    for (unsigned r = 0; r < 8; r++)
        for (unsigned k = 0; k < 2; k++)
            p->rest[n++] = (size_t)(height * (2 * r + 1) / 16) * pitch + width * (9 + 4 * k) / 16;
    for (unsigned r = 0; r < 2; r++)
        for (unsigned k = 0; k < 2; k++)
            p->rest[n++] = (size_t)(height * (13 + 2 * r) / 16) * pitch + width * (1 + 4 * k) / 16;

    const unsigned qr[4] = {height / 8, height / 4, height * 3 / 8, height * 3 / 16};
    const unsigned qc[4] = {width / 8, width * 3 / 8, width / 4, width * 5 / 16};

    for (int i = 0; i < 4; i++)
        p->quarter[i] = (size_t)qr[i] * pitch + qc[i];

    for (int i = 0; i < 2; i++) {
        size_t at = (size_t)(height / 16 * (i + 1)) * pitch + width / 8 * (i + 1);
        p->uv_whole[i] = (size_t)height * pitch + at;
        p->uv_own[i]   = colorpic_own_uv(p) + at;
    }
}

static inline bool colorpic_words(const uint8_t *data, const size_t *at, int n, uint64_t *seen)
{
    bool changed = false;

    for (int i = 0; i < n; i++) {
        uint64_t now;
        memcpy(&now, data + at[i], sizeof(now));
        changed |= now != seen[i];
        seen[i] = now;
    }
    return changed;
}

/* A new picture in buffer `index`: what the camera's pictures are (COLORPIC_*). */
static inline int colorpic_look(colorpic_t *p, int index, const uint8_t *data)
{
    if (index < 0 || index >= COLORPIC_MAX_INDEX)
        return p->kind;

    bool had = p->seen[index].have;
    bool rest     = colorpic_words(data, p->rest, COLORPIC_REST, p->seen[index].rest);
    bool quarter  = colorpic_words(data, p->quarter, 4, p->seen[index].quarter);
    bool uv_whole = colorpic_words(data, p->uv_whole, 2, p->seen[index].uv_whole);
    bool uv_own   = colorpic_words(data, p->uv_own, 2, p->seen[index].uv_own);

    p->seen[index].have = true;
    p->changed = !had || rest || quarter;
    p->doubt = false;
    if (!had)
        return p->kind;

    if (rest) {
        p->switches += p->kind == COLORPIC_HALF;
        p->kind = COLORPIC_WHOLE;
        p->quarter_only = 0;
        /* (where a half-size picture's Cb,Cr rows are is XRService's, and stays known) */
        if (p->uv == COLORPIC_UV_UNKNOWN)
            p->votes_whole = p->votes_own = 0;
        return p->kind;
    }

    if (!quarter)       /* nothing changed: a picture too dark to tell by */
        return p->kind;

    if (p->kind != COLORPIC_HALF && ++p->quarter_only >= COLORPIC_HALF_AFTER) {
        p->switches += p->kind == COLORPIC_WHOLE;
        p->kind = COLORPIC_HALF;
    }
    p->doubt = p->kind == COLORPIC_WHOLE;

    if (p->kind == COLORPIC_HALF && p->uv == COLORPIC_UV_UNKNOWN) {
        p->votes_whole += uv_whole && !uv_own;
        p->votes_own   += uv_own && !uv_whole;
        if (p->votes_whole >= COLORPIC_UV_VOTES && p->votes_whole >= 4 * p->votes_own)
            p->uv = COLORPIC_UV_WHOLE;
        else if (p->votes_own >= COLORPIC_UV_VOTES && p->votes_own >= 4 * p->votes_whole)
            p->uv = COLORPIC_UV_OWN;
    }

    return p->kind;
}

/* The ring image's size for a camera at 1/scale: out_w x out_h of Y, then out_h/2 rows of Cb,Cr. */
static inline size_t colorpic_bytes(unsigned out_w, unsigned out_h)
{
    return (size_t)out_w * out_h + (size_t)out_w * (out_h / 2);
}

/*
 * The picture in `data` into `dst` as NV12, out_w = width/scale by out_h = height/scale,
 * out_w bytes a row (scale: 2 or more, and even). Returns the mean of a sparse grid of its
 * Y, or -1 while what the buffers hold isn't known (nothing written).
 *
 * A whole picture's Y is every scale'th pixel of every scale'th row, averaged with the
 * pixel after it (its row is read anyway); a half-size one's is taken from the quarter.
 *
 * It runs for every colour picture a hand is drawn from (two cameras, 30 a second each), so the
 * half-size copy of a whole picture has a NEON path: the same bytes as the plain loops, which
 * `plain` keeps to (tests/colorpic_test.c compares the two).
 */
static inline double colorpic_copy_as(const colorpic_t *p, const uint8_t *data, unsigned scale, uint8_t *dst, bool plain)
{
    (void)plain;

    if (p->kind == COLORPIC_UNKNOWN || scale < 2 || scale % 2)
        return -1;

    const unsigned out_w = p->width / scale, out_h = p->height / scale;
    const bool whole = p->kind == COLORPIC_WHOLE;
    const unsigned step = whole ? scale : scale / 2;
    uint64_t sum = 0, n = 0;

    for (unsigned y = 0; y < out_h; y++) {

        const uint8_t *row = data + (size_t)y * step * p->pitch;
        uint8_t *out = dst + (size_t)y * out_w;

        if (whole) {
            unsigned x = 0;
#ifdef COLORPIC_NEON
            /* half size, the usual: sixteen pixels a step, each the same rounded mean of its pair */
            if (step == 2 && !plain)
                for (; x + 16 <= out_w; x += 16) {
                    const uint8x16x2_t pair = vld2q_u8(row + 2 * x);
                    vst1q_u8(out + x, vrhaddq_u8(pair.val[0], pair.val[1]));
                }
#endif
            for (; x < out_w; x++)
                out[x] = (uint8_t)((row[x * step] + row[x * step + 1] + 1) >> 1);
        }
        else if (step == 1)
            memcpy(out, row, out_w);
        else
            for (unsigned x = 0; x < out_w; x++)
                out[x] = row[x * step];

        if (y % 8 == 0)
            for (unsigned x = 0; x < out_w; x += 8, n++)
                sum += out[x];
    }

    uint8_t *uv = dst + (size_t)out_w * out_h;
    const size_t uv_bytes = (size_t)out_w * (out_h / 2);

    if (!whole && p->uv == COLORPIC_UV_UNKNOWN) {
        memset(uv, 128, uv_bytes);
        return n ? (double)sum / (double)n : 0.0;
    }

    const uint8_t *base = data + (whole || p->uv == COLORPIC_UV_WHOLE ? (size_t)p->height * p->pitch : colorpic_own_uv(p));

    for (unsigned y = 0; y < out_h / 2; y++) {

        const uint8_t *row = base + (size_t)y * step * p->pitch;
        uint8_t *out = uv + (size_t)y * out_w;

        if (step == 1) {
            memcpy(out, row, out_w);
            continue;
        }

        unsigned x = 0;
#ifdef COLORPIC_NEON
        if (step == 2 && !plain)      /* every other Cb,Cr pair, sixteen a step */
            for (; x + 16 <= out_w / 2; x += 16) {
                const uint8x16x4_t four = vld4q_u8(row + 4 * x);
                const uint8x16x2_t pair = {{four.val[0], four.val[1]}};
                vst2q_u8(out + 2 * x, pair);
            }
#endif
        for (; x < out_w / 2; x++) {
            out[2 * x]     = row[2 * x * step];
            out[2 * x + 1] = row[2 * x * step + 1];
        }
    }

    return n ? (double)sum / (double)n : 0.0;
}

static inline double colorpic_copy(const colorpic_t *p, const uint8_t *data, unsigned scale, uint8_t *dst)
{
    return colorpic_copy_as(p, data, scale, dst, false);
}
