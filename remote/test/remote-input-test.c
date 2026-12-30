// remote-input.c: where a point of krdp's picture lands in the workspace, and no XInput2
// events for xfreerdp. Offline.
#include <dlfcn.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static double g_gotX, g_gotY;
static struct ei_device *g_gotDevice;
static int g_failed;

static void Libei(struct ei_device *device, double x, double y) {
    g_gotDevice = device;
    g_gotX = x, g_gotY = y;
}
static void *FakeDlsym(void *handle, const char *name) {
    (void)handle, (void)name;
    return *(void **)&(void (*)(struct ei_device *, double, double)){Libei};
}
#define dlsym FakeDlsym
#include "../remote-input.c"

static void Expect(const char *what, const char *at, double x, double y, double wantX, double wantY) {
    g_x = g_y = 0, g_scale = 1;
    if (at) setenv("FT_KRDP_POINTER", at, 1);
    else unsetenv("FT_KRDP_POINTER");
    Read();
    struct ei_device *device = (struct ei_device *)&g_failed;
    ei_device_pointer_motion_absolute(device, x, y);
    int ok = g_gotDevice == device && fabs(g_gotX - wantX) < 1e-6 && fabs(g_gotY - wantY) < 1e-6;
    printf("%s %s: %g,%g\n", ok ? "ok  " : "FAIL", what, g_gotX, g_gotY);
    if (!ok) g_failed = 1;
}

int main(void) {
    Expect("no place given: as krdp sent it", NULL, 100, 50, 100, 50);
    Expect("the first screen", "0 0 1000", 100, 50, 100, 50);
    Expect("a screen to the right, lower", "1920 120 1000", 100, 50, 2020, 170);
    Expect("a 150% screen", "0 4000 1500", 300, 150, 200, 4100);
    Expect("a screen left of the origin", "-1920 0 2000", 200, 100, -1820, 50);
    Expect("not a place", "left", 100, 50, 100, 50);
    Expect("no scale", "10 10 0", 100, 50, 100, 50);
    if (XISelectEvents(NULL, 0, NULL, 1) != 0) g_failed = 1;
    return g_failed;
}
