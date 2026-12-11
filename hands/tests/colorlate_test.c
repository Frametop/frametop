/*
 * hands/camd/colorlate.h: when ft-camd starts again for colour cameras it didn't attach. No device.
 *
 *   gcc -std=gnu11 -Wall -Wextra -Werror hands/tests/colorlate_test.c -o build/tests/colorlate-test
 */
#include "../camd/colorlate.h"

#include <stdio.h>

static int failures;

#define CHECK(cond, ...) do { if (!(cond)) { failures++; fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
    fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

/* A colour camera (minor 0) and an eye camera (minor 6) stream unattached; each asked once */
static void streams(colorlate_t *s)
{
    colorlate_frame(s, 0, true);
    colorlate_frame(s, 6, true);
    colorlate_frame(s, 0, true);
    int m;
    while ((m = colorlate_pending(s)) >= 0)
        colorlate_answer(s, m, m == 0);
}

int main(void)
{
    CHECK(colorlate_wanted(""), "nothing set: colour hands are the default");
    CHECK(!colorlate_wanted("0"), "grey hands");
    CHECK(colorlate_wanted("1"), "colour hands");

    CHECK(colorlate_is_color(V4L2_PIX_FMT_NV12, 2464), "the Arcturus sensor");
    CHECK(!colorlate_is_color(V4L2_PIX_FMT_NV12, 1056), "the side pair through the ISP");
    CHECK(!colorlate_is_color(V4L2_PIX_FMT_GREY, 2464), "not NV12");

    /* SteamVR restarted: the colour cameras come after ft-camd started */
    colorlate_t late = { .allowed = true, .wanted_start = true, .wanted_now = true };
    CHECK(!colorlate_restart(&late), "nothing streams yet");
    colorlate_frame(&late, 6, true);
    CHECK(colorlate_pending(&late) == 6, "the eye camera is asked about");
    colorlate_answer(&late, 6, false);
    CHECK(colorlate_pending(&late) < 0 && !colorlate_restart(&late), "an eye camera isn't one");
    colorlate_frame(&late, 6, true);
    CHECK(colorlate_pending(&late) < 0, "asked once");
    streams(&late);
    CHECK(colorlate_restart(&late), "the colour cameras came: start again");

    /* the colour switch turned on while ft-camd ran without them (XRService had them all along) */
    colorlate_t off = { .allowed = true, .wanted_start = false, .wanted_now = false, .xr_had_color = true };
    streams(&off);
    CHECK(!colorlate_restart(&off), "still off");
    off.wanted_now = true;
    CHECK(colorlate_restart(&off), "switched on: start again");

    /* wanted from the start and there, but their buffers couldn't be mapped: no restart loop */
    colorlate_t failed = { .allowed = true, .wanted_start = true, .wanted_now = true, .xr_had_color = true };
    streams(&failed);
    CHECK(!colorlate_restart(&failed), "tried already");

    /* ... but ft-camd looked before XRService had set their buffers up: they're there now */
    failed.changed = true;
    CHECK(colorlate_restart(&failed), "buffers came after the look: start again");

    colorlate_t attached = { .allowed = true, .wanted_start = true, .wanted_now = true, .attached = true };
    streams(&attached);
    CHECK(!colorlate_restart(&attached), "attached already");

    colorlate_t no_flag = { .allowed = false, .wanted_start = true, .wanted_now = true };
    streams(&no_flag);
    CHECK(!colorlate_restart(&no_flag), "no --with-color");

    /* another app streams them (Camera Control's Room View): not ours to wait for, until XRService has them */
    colorlate_t other = { .allowed = true, .wanted_start = true, .wanted_now = true };
    colorlate_frame(&other, 0, false);
    CHECK(colorlate_pending(&other) < 0 && !colorlate_restart(&other), "another app's colour cameras");
    streams(&other);
    CHECK(colorlate_restart(&other), "XRService has them again: start again");

    colorlate_frame(&late, -1, true);
    colorlate_frame(&late, COLORLATE_MINORS, true);
    CHECK(colorlate_pending(&late) < 0, "minors out of range are ignored");

    if (failures)
        return 1;
    printf("colorlate: ok\n");
    return 0;
}
