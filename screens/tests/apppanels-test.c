// screens/apppanels.c, offline: the socket where programs ask for panels of their own
// (docs/app-panels.md), with the real remote.c behind it and SteamVR stubbed. A socket name of
// its own, so it's safe next to the live desktop.
// Built by `just test-c` (justfile) with -DHELLO_MS=300, so a silent connection is closed soon.
#define _GNU_SOURCE
#include <fcntl.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include "apppanels.h"
#include "remote.h"

int ft_vr_modifiers(uint32_t f, uint64_t *o, int m) { (void)f, (void)m; o[0] = 0; return 1; }
bool ft_vr_screen_present(int i, const void *k, const struct ft_dmabuf *b) { (void)i, (void)k, (void)b; return true; }
void ft_vr_forget(const void *k) { (void)k; }
enum ft_attention ft_vr_screen_attention(int i) { (void)i; return FT_HIDDEN; }
void ft_vr_screen_destroy(int i) { (void)i; }
bool ft_vr_remote_create(int i, const char *l, double m, bool *r) { (void)i, (void)l, (void)m; *r = false; return true; }
void ft_vr_remote_named(int i, const char *h, const char *a) { (void)i, (void)h, (void)a; }
void ft_vr_remote_scale(int i, double s, int w, int h, bool a) { (void)i, (void)s, (void)w, (void)h, (void)a; }

static struct wl_event_loop *g_loop;
static char g_name[64];
static int g_failed;

static void check(const char *what, bool ok) {
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    g_failed += !ok;
}

static void run(int how_long) {
    struct timespec a, b;
    clock_gettime(CLOCK_MONOTONIC, &a);
    do {
        wl_event_loop_dispatch(g_loop, 5);
        ft_apppanels_tick();
        ft_remote_tick();
        clock_gettime(CLOCK_MONOTONIC, &b);
    } while ((b.tv_sec - a.tv_sec) * 1000 + (b.tv_nsec - a.tv_nsec) / 1000000 < how_long);
}

static int dial(const char *hello) {
    struct sockaddr_un a = {.sun_family = AF_UNIX};
    memcpy(a.sun_path + 1, g_name, strlen(g_name));
    const int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0);
    if (connect(fd, (struct sockaddr *)&a, (socklen_t)(offsetof(struct sockaddr_un, sun_path) + 1 + strlen(g_name)))) return -1;
    if (hello) send(fd, hello, strlen(hello), 0);
    run(30);
    return fd;
}

// The next message starts with `want`.
static bool hears(int fd, const char *want) {
    char m[600] = "";
    const ssize_t n = recv(fd, m, sizeof m - 1, 0);
    if (n > 0 && !strncmp(m, want, strlen(want))) return true;
    printf("      heard '%s', not '%s'\n", n > 0 ? m : "nothing", want);
    return false;
}

static bool closed(int fd) {
    char m[8];
    return recv(fd, m, sizeof m, 0) == 0;
}

int main(void) {
    // Without SteamVR it is never set up: what runs every tick and at the end leaves fd 0 alone.
    dup2(open("/dev/null", O_RDONLY), 0);
    ft_apppanels_tick();
    ft_apppanels_shutdown();
    check("not set up, it closes nothing", fcntl(0, F_GETFD) != -1);

    struct wl_display *display = wl_display_create();
    g_loop = wl_display_get_event_loop(display);
    snprintf(g_name, sizeof g_name, "ft_panels_test_%d", (int)getpid());
    ft_remote_init(g_loop, true);
    ft_apppanels_init(g_loop, g_name);

    const int one = dial("panel helioglass display-1 1920x1080 1.6 Studio");
    check("a panel gets its number, then what SteamVR imports", hears(one, "ok 116") && hears(one, "modifiers 0"));
    check("...and how much of it is seen", hears(one, "attention hidden"));
    const int twice = dial("panel helioglass display-1 1920x1080 1.6 Studio");
    check("the same panel twice is refused", hears(twice, "no app:helioglass/display-1 is open already") && closed(twice));

    const char *bad[] = {"hello", "panel a/b key 800x600 1.0", "panel app k:1 800x600 1.0", "panel app key 63x600 1.0",
                         "panel app key 800x9000 1.0", "panel app key 800x600 0.1", "panel app key 800x600 nan",
                         "panel 0123456789012345678901234567890123456789012345678901234567890 key 800x600 1.0"};
    bool all = true;
    for (size_t i = 0; i < sizeof bad / sizeof *bad; ++i) {
        const int fd = dial(bad[i]);
        all = hears(fd, "no ") && closed(fd) && all;
        close(fd);
    }
    check("what isn't a panel is told why and closed", all);

    const int silent = dial(NULL);
    run(400);
    check("a connection that says nothing is closed", hears(silent, "no the panel message") && closed(silent));

    ft_remote_hold("paused", true);
    check("away for a game", hears(one, "away on game"));
    const int late = dial("panel other-app main 800x600 1.0");
    check("a panel that comes meanwhile hears it too", hears(late, "ok 115") && hears(late, "modifiers") && hears(late, "away on game"));
    ft_remote_hold(NULL, false);
    check("...and when it ends", hears(one, "away off"));

    close(late);
    run(30);
    check("a closed connection takes its panel", !ft_remote_is(114) && ft_remote_is(115));
    ft_apppanels_shutdown();
    ft_remote_shutdown();
    wl_display_destroy(display);
    return g_failed ? 1 : 0;
}
