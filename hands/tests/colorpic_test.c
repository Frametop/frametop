/*
 * hands/camd/colorpic.h on made-up buffers: telling whole pictures from half-size ones, finding
 * a half-size picture's Cb,Cr rows, and what each kind puts in the ring. No device.
 *
 *   gcc -std=gnu11 -Wall -Wextra -Werror hands/tests/colorpic_test.c -o build/tests/colorpic-test
 */
#include "../camd/colorpic.h"

#include <stdio.h>
#include <stdlib.h>

static int failures;

#define CHECK(cond, ...) do { if (!(cond)) { failures++; fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
    fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

/* A small camera with the real one's shape: rows wider than the picture, Cb,Cr after the Y */
enum { W = 64, H = 64, PITCH = 96, BUFS = 4 };
#define BYTES ((size_t)PITCH * (H + H / 2))

static uint8_t bufs[BUFS][BYTES];
static unsigned noise = 1;

static uint8_t rnd(void)
{
    noise = noise * 1103515245u + 12345u;
    return (uint8_t)(noise >> 16);
}

/* Noise over w x h bytes at `at`: a live picture there */
static void live(uint8_t *buf, size_t at, unsigned w, unsigned h)
{
    for (unsigned y = 0; y < h; y++)
        for (unsigned x = 0; x < w; x++)
            buf[at + (size_t)y * PITCH + x] = rnd();
}

static void whole_picture(uint8_t *buf)
{
    live(buf, 0, W, H);
    live(buf, (size_t)H * PITCH, W, H / 2);
}

/* A half-size picture, its Cb,Cr rows after the whole Y rows (uv_own false) or after its own */
static void half_picture(uint8_t *buf, bool uv_own)
{
    live(buf, 0, W / 2, H / 2);
    live(buf, (size_t)(uv_own ? H / 2 : H) * PITCH, W / 2, H / 4);
}

static int rounds(colorpic_t *p, int n, void (*fill)(uint8_t *, bool), bool arg)
{
    int kind = p->kind;

    for (int i = 0; i < n; i++) {
        if (fill)
            fill(bufs[i % BUFS], arg);
        else
            whole_picture(bufs[i % BUFS]);
        kind = colorpic_look(p, i % BUFS, bufs[i % BUFS]);
    }
    return kind;
}

int main(void)
{
    colorpic_t p;
    static uint8_t out[W * H];

    /* nothing known before a buffer has come round twice */
    colorpic_init(&p, W, H, PITCH);
    memset(bufs, 0, sizeof bufs);
    CHECK(rounds(&p, BUFS, NULL, false) == COLORPIC_UNKNOWN, "a first round tells nothing");
    CHECK(colorpic_copy(&p, bufs[0], 2, out) < 0, "nothing is copied while the kind isn't known");
    CHECK(rounds(&p, 1, NULL, false) == COLORPIC_WHOLE, "a change outside the quarter: whole pictures");

    /* a whole picture at half size: pairs of pixels averaged, every second pair of Cb,Cr */
    for (unsigned y = 0; y < H + H / 2; y++)
        for (unsigned x = 0; x < W; x++)
            bufs[0][(size_t)y * PITCH + x] = (uint8_t)(y < H ? x + y : 100 + (x & 1) * 50 + x / 2);
    double mean = colorpic_copy(&p, bufs[0], 2, out);
    CHECK(mean > 0, "a whole picture copies (mean %.1f)", mean);
    CHECK(out[0] == 1 && out[5] == 11 && out[(size_t)3 * (W / 2) + 5] == 17, "Y: (x + x+1) / 2 of every second row: %d %d %d",
          out[0], out[5], out[(size_t)3 * (W / 2) + 5]);
    const uint8_t *uv = out + (size_t)(W / 2) * (H / 2);
    CHECK(uv[0] == 100 && uv[1] == 150 && uv[2] == 102 && uv[3] == 152, "Cb,Cr: every second pair: %d %d %d %d", uv[0], uv[1],
          uv[2], uv[3]);
    CHECK(colorpic_bytes(W / 2, H / 2) == (size_t)(W / 2) * (H / 2) * 3 / 2, "NV12's size");
    CHECK(colorpic_copy(&p, bufs[0], 3, out) < 0 && colorpic_copy(&p, bufs[0], 1, out) < 0, "odd scales and 1 are refused");

    /* half-size pictures, Cb,Cr after the whole Y rows */
    colorpic_init(&p, W, H, PITCH);
    memset(bufs, 0, sizeof bufs);
    CHECK(rounds(&p, BUFS + COLORPIC_HALF_AFTER - 1, half_picture, false) == COLORPIC_UNKNOWN, "not half-size before %d pictures say so",
          COLORPIC_HALF_AFTER);
    CHECK(rounds(&p, 1, half_picture, false) == COLORPIC_HALF, "the quarter alone changing: half-size pictures");
    CHECK(p.uv == COLORPIC_UV_UNKNOWN, "where the Cb,Cr rows are isn't known yet");
    memset(out, 0, sizeof out);
    CHECK(colorpic_copy(&p, bufs[0], 2, out) >= 0 && uv[0] == 128 && uv[(W / 2) * (H / 4) - 1] == 128, "until then, grey");
    CHECK(memcmp(out, bufs[0], W / 2) == 0 && memcmp(out + W / 2, bufs[0] + PITCH, W / 2) == 0, "its Y is the quarter, as it is");
    rounds(&p, 2 * COLORPIC_UV_VOTES, half_picture, false);
    CHECK(p.uv == COLORPIC_UV_WHOLE, "Cb,Cr after the whole Y rows: found (%d)", p.uv);
    colorpic_copy(&p, bufs[1], 2, out);
    CHECK(memcmp(uv, bufs[1] + (size_t)H * PITCH, W / 2) == 0, "and copied from there");

    /* ...and after its own */
    colorpic_init(&p, W, H, PITCH);
    memset(bufs, 0, sizeof bufs);
    rounds(&p, BUFS + COLORPIC_HALF_AFTER + 2 * COLORPIC_UV_VOTES, half_picture, true);
    CHECK(p.kind == COLORPIC_HALF && p.uv == COLORPIC_UV_OWN, "Cb,Cr after its own Y rows: found (%d, %d)", p.kind, p.uv);
    colorpic_copy(&p, bufs[2], 2, out);
    CHECK(memcmp(uv, bufs[2] + (size_t)(H / 2) * PITCH, W / 2) == 0, "and copied from there");
    /* at a quarter of the sensor's size: every second pixel of the half-size picture */
    colorpic_copy(&p, bufs[2], 4, out);
    CHECK(out[1] == bufs[2][2] && out[W / 4] == bufs[2][2 * PITCH], "1/4: every second pixel and row of the quarter");

    /* whole pictures again (the binning switched off): at the first change outside the quarter,
     * and where a half-size picture's Cb,Cr rows are stays known */
    CHECK(rounds(&p, 1, NULL, false) == COLORPIC_WHOLE && p.uv == COLORPIC_UV_OWN, "back to whole at once");
    CHECK(!p.doubt && p.switches == 1, "a whole picture is no doubt (%d), one switch (%u)", p.doubt, p.switches);
    rounds(&p, BUFS, NULL, false);

    /* ...and half-size again (SteamVR's automatic binning, 2026-12-09): each buffer's rows round
     * the quarter keep its last whole picture. Not one picture with them goes out as whole: the
     * first is left out (doubt), the next decides */
    half_picture(bufs[0], true);
    CHECK(colorpic_look(&p, 0, bufs[0]) == COLORPIC_WHOLE && p.doubt, "the first half-size picture after whole ones: left out");
    half_picture(bufs[1], true);
    CHECK(colorpic_look(&p, 1, bufs[1]) == COLORPIC_HALF && !p.doubt && p.switches == 2, "the second: half-size (%d, %u)", p.doubt,
          p.switches);
    colorpic_copy(&p, bufs[1], 2, out);
    CHECK(memcmp(out, bufs[1], W / 2) == 0 && memcmp(uv, bufs[1] + (size_t)(H / 2) * PITCH, W / 2) == 0,
          "its quarter and Cb,Cr, in colour at once");

    /* a whole picture dark round the quarter but for one place still counts as whole */
    colorpic_init(&p, W, H, PITCH);
    memset(bufs, 0, sizeof bufs);
    rounds(&p, 2 * BUFS, NULL, false);
    for (int i = 0; i < 3 * BUFS; i++) {
        uint8_t *b = bufs[i % BUFS];
        memset(b, 0, BYTES);
        live(b, 0, W / 2, H / 2);
        b[p.rest[COLORPIC_REST - 1 - i % 3]] = rnd() | 1;   /* one live byte somewhere outside it */
        CHECK(colorpic_look(&p, i % BUFS, b) == COLORPIC_WHOLE, "one place outside the quarter changing: whole (%d)", i);
    }

    /* a picture that doesn't change (the dark) decides nothing */
    colorpic_init(&p, W, H, PITCH);
    memset(bufs, 0, sizeof bufs);
    for (int i = 0; i < 4 * COLORPIC_HALF_AFTER; i++)
        colorpic_look(&p, i % BUFS, bufs[i % BUFS]);
    CHECK(p.kind == COLORPIC_UNKNOWN, "unchanging buffers: unknown");
    CHECK(colorpic_look(&p, COLORPIC_MAX_INDEX, bufs[0]) == COLORPIC_UNKNOWN && colorpic_look(&p, -1, bufs[0]) == COLORPIC_UNKNOWN,
          "an index out of range is left alone");

    /* the fast copy of a whole picture is the plain one, byte for byte: sizes that leave a tail
     * after the sixteen-pixel steps, and one too narrow for any */
    for (unsigned w = 24; w <= 232; w += 104) {
        const unsigned h = 64, pitch = w + 24;
        static uint8_t src[(232 + 24) * 64 * 3 / 2], fast[232 * 64], slow[232 * 64];
        colorpic_init(&p, w, h, pitch);
        p.kind = COLORPIC_WHOLE;
        for (size_t i = 0; i < (size_t)pitch * h * 3 / 2; i++)
            src[i] = rnd();
        for (unsigned scale = 2; scale <= 4; scale += 2) {
            memset(fast, 1, sizeof fast), memset(slow, 2, sizeof slow);
            const double a = colorpic_copy_as(&p, src, scale, fast, false), b = colorpic_copy_as(&p, src, scale, slow, true);
            const size_t n = colorpic_bytes(w / scale, h / scale);
            CHECK(a == b && memcmp(fast, slow, n) == 0 && fast[n] == 1, "the fast copy is the plain one (%u wide, 1/%u)", w, scale);
        }
    }

    if (failures)
        return fprintf(stderr, "%d failed\n", failures), 1;
    printf("colorpic: ok\n");
    return 0;
}
