// Preloaded into the two programs remote access's pointer goes through (session/vnc-bridge.sh and
// remote/krdp_start.py), each of which puts it in the wrong place:
//
// xfreerdp takes XInput2 events from Xvnc's own pointer device. Those say where the pointer was
// before the move (FreeRDP 3.34.2 on TigerVNC 1.16.2), and krdp clicks where the last move was, so
// clicks landed one move behind. With no XInput2 events selected, xfreerdp uses the X server's
// plain ones, which say where the pointer is.
//
// krdpserver streams one screen of the desktop (--monitor) and sends the pointer to KWin over
// libei in that picture's pixels, as if the screen sat at 0,0 of the workspace with a scale of 1
// (krdp 6.8.4: PlasmaScreencastV1Session::sendEvent passes no region). On any other screen its
// clicks would land elsewhere, so this moves them: FT_KRDP_POINTER="X Y SCALE" is the screen's
// place in the workspace, in logical units, and its scale in thousandths. Without it nothing
// changes.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>

struct ei_device;

static double g_x, g_y, g_scale = 1;
static void (*g_real)(struct ei_device *, double, double);

__attribute__((constructor)) static void Read(void) {
    // Whole numbers for the place, and the scale in thousandths: no decimal point for a locale
    // to read its own way.
    const char *at = getenv("FT_KRDP_POINTER");
    int x, y, scale;
    if (at && sscanf(at, "%d %d %d", &x, &y, &scale) == 3 && scale > 0)
        g_x = x, g_y = y, g_scale = scale / 1000.0;
}

__attribute__((visibility("default"))) void
ei_device_pointer_motion_absolute(struct ei_device *device, double x, double y) {
    if (!g_real) *(void **)&g_real = dlsym(RTLD_NEXT, "ei_device_pointer_motion_absolute");
    if (g_real) g_real(device, g_x + x / g_scale, g_y + y / g_scale);
}

__attribute__((visibility("default"))) int
XISelectEvents(void *display, unsigned long window, void *masks, int count) {
    (void)display, (void)window, (void)masks, (void)count;
    return 0;  // Success
}
