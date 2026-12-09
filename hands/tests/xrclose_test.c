/*
 * hands/camd/xrclose.c, offline: ft-camd tells XRService's close of a camera node from its own
 * and other readers'. Made-up nodes (files in a temporary folder) and a made-up /proc whose
 * XRService holds them by symlinks; real inotify.
 *
 *   gcc -std=gnu11 -Wall -Wextra -Werror hands/tests/xrclose_test.c -o build/tests/xrclose-test
 */
#include "../camd/xrclose.c"

#include <fcntl.h>
#include <stdlib.h>
#include <sys/stat.h>

static int failures;

#define CHECK(cond, ...) do { if (!(cond)) { failures++; fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
    fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

static void touch_close(const char *path)
{
    int fd = open(path, O_RDWR);
    if (fd >= 0)
        close(fd);
}

int main(void)
{
    char root[] = "/tmp/xrclose-test-XXXXXX";
    if (!mkdtemp(root))
        return perror("mkdtemp"), 1;
    char node0[128], node1[128], proc[128], fddir[160], link0[200], link1[200];
    snprintf(node0, sizeof node0, "%s/video0", root);
    snprintf(node1, sizeof node1, "%s/video3", root);
    snprintf(proc, sizeof proc, "%s/proc", root);
    snprintf(fddir, sizeof fddir, "%s/42/fd", proc);
    snprintf(link0, sizeof link0, "%s/122", fddir);
    snprintf(link1, sizeof link1, "%s/123", fddir);
    close(open(node0, O_CREAT | O_RDWR, 0600));
    close(open(node1, O_CREAT | O_RDWR, 0600));
    mkdir(proc, 0700);
    char d42[160];
    snprintf(d42, sizeof d42, "%s/42", proc);
    mkdir(d42, 0700);
    mkdir(fddir, 0700);
    CHECK(!symlink(node0, link0) && !symlink(node1, link1), "symlinks");

    xrclose_t w;
    const char *paths[] = { node0, node1 };
    CHECK(xrclose_open(&w, 42, paths, 2, proc), "open: %s", strerror(errno));
    CHECK(w.n == 2, "two watches, not %d", w.n);
    CHECK(xrclose_check(&w) == NULL, "nothing closed yet");

    touch_close(node0);      /* ft-camd's own question (or another reader's): XRService still holds it */
    CHECK(xrclose_check(&w) == NULL, "a close while XRService holds the node isn't its");
    CHECK(xrclose_holds(proc, 42, node1), "holds video3");
    CHECK(!xrclose_holds(proc, 42, "/dev/video9"), "doesn't hold what it has no descriptor for");
    CHECK(xrclose_holds(proc, 7, node0), "an unreadable pid counts as holding (can't tell)");

    unlink(link1);           /* XRService closes video3 */
    touch_close(node1);
    const char *gone = xrclose_check(&w);
    CHECK(gone && !strcmp(gone, node1), "XRService's close of video3 is told: %s", gone ? gone : "(none)");
    CHECK(xrclose_check(&w) == NULL, "told once");
    CHECK(xrclose_settle(&w, 20, 60, 10, NULL) == XRCLOSE_TIMEOUT, "not settled while video3 is still closed");
    CHECK(!symlink(node1, link1), "symlink again");   /* XRService opens video3 again */
    CHECK(xrclose_settle(&w, 20, 200, 10, NULL) == XRCLOSE_SETTLED, "settled once it holds both again");
    xrclose_t other = w;
    other.pid = 7;
    CHECK(xrclose_settle(&other, 20, 200, 10, NULL) == XRCLOSE_GONE, "an exited XRService isn't waited for");
    unlink(link1);           /* another app keeps video3 (the colour cameras, Camera Control) */
    CHECK(xrclose_settle(&w, 20, 60, 10, NULL) == XRCLOSE_TIMEOUT, "video3 waited for until spared");
    xrclose_spare(&w, node1);
    xrclose_spare(&w, "/dev/video9");  /* not watched: nothing */
    CHECK(xrclose_settle(&w, 20, 200, 10, NULL) == XRCLOSE_SETTLED, "a spared node isn't waited for");
    CHECK(!symlink(node1, link1), "symlink again");
    volatile sig_atomic_t quit = 1;
    CHECK(xrclose_settle(&w, 20, 60000, 10, &quit) == XRCLOSE_STOPPED, "a stop ends the wait at once");

    xrclose_close(&w);
    CHECK(xrclose_check(&w) == NULL, "closed: nothing");

    unlink(link0), unlink(link1), rmdir(fddir), rmdir(d42), rmdir(proc), unlink(node0), unlink(node1), rmdir(root);
    if (failures)
        return fprintf(stderr, "%d failed\n", failures), 1;
    puts("xrclose-test: ok");
    return 0;
}
