// Preloaded into krdpserver (remote/krdp_start.py). krdp streams one screen of the desktop
// (--monitor) and sends the pointer to KWin over libei in that picture's pixels, as if the
// screen sat at 0,0 of the workspace with a scale of 1 (still so in krdp 6.8.4:
// PlasmaScreencastV1Session::sendEvent passes no region). On any other screen its clicks
// would land elsewhere, so this moves them: FT_KRDP_POINTER="X Y SCALE" is the screen's
// place in the workspace, in logical units, and its scale in thousandths. Without it nothing changes.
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
