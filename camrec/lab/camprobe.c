/*
 * camprobe - what do SteamVR's camera buffers hold right now? A lab tool; it only reads.
 *
 * XRService keeps the Arcturus colour cameras running for Room View. This borrows every large
 * DMA-BUF XRService holds, read-only, as ft-camd borrows the tracking cameras' (pidfd_getfd).
 * For --seconds it notes when each buffer changes, at the top and near the end of its image,
 * beside the cameras' v4l2_dqbuf events. Then it saves a copy of the image-sized ones to
 * --out, to look at offline (camrec/lab/camlook.py).
 *
 * It never calls DMA_BUF_IOCTL_SYNC. A read sync invalidates the CPU's cache for the whole
 * buffer, and that discards a line another CPU wrote and hasn't flushed: a glitch in the
 * wearer's Room View if XRService fills any of these from the CPU. It cleans and invalidates
 * only the cache lines it samples (dc civac), which loses nothing.
 *
 * Needs root for the setup (sudo; it drops to the user who ran sudo before it writes a file).
 *
 * Build: camrec/lab/build.sh, in the dev container. Linked statically: it runs on the host.
 */

#define _GNU_SOURCE

#include "../../hands/camd/tp.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <setjmp.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <time.h>
#include <unistd.h>

#ifndef SYS_pidfd_open
#define SYS_pidfd_open 434
#endif

#ifndef SYS_pidfd_getfd
#define SYS_pidfd_getfd 438
#endif

#define MAX_BUFS    512
#define MAX_CHANGES 2048
#define MAX_DQ      8192
#define NFRAC       3
#define NWORD       2       /* words sampled per fraction, a kilobyte apart: one may sit in row padding */

/* Where a buffer is sampled, as fractions of its size. An NV12-like buffer's luma ends at 2/3. */
static const double TOP[NFRAC]    = { 0.02, 0.06, 0.10 };
static const double BOTTOM[NFRAC] = { 0.55, 0.60, 0.64 };

typedef struct {
    int            xfd;                 /* the descriptor's number in XRService */
    unsigned long  ino;
    size_t         size;
    char           exporter[32];
    const uint8_t *map;
    uint64_t       last[2][NFRAC * NWORD];
    uint64_t       changed[2][MAX_CHANGES];     /* when the top (0) and the bottom (1) changed, ns */
    int            nchanged[2];
} buf_t;

typedef struct {
    uint64_t time;
    int      minor, index;
    uint32_t seq;
} dq_t;

static buf_t bufs[MAX_BUFS];
static int   nbufs;
static dq_t  dqs[MAX_DQ];
static int   ndqs;

static tp_event_t ev_dqbuf;
static int        f_minor, f_index, f_seq;

static sigjmp_buf no_civac;
static bool       have_civac = true;

static void die(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    fprintf(stderr, "camprobe: ");
    vfprintf(stderr, fmt, ap);
    fprintf(stderr, "\n");
    va_end(ap);
    exit(1);
}

static uint64_t mono_ns(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);

    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

/* The next read of this line comes from memory, where a device's write landed. */
static inline void refetch(const void *p)
{
#ifdef __aarch64__
    if (have_civac)
        __asm__ volatile("dc civac, %0" : : "r"(p) : "memory");
#else
    (void)p;
#endif
}

static void on_sigill(int sig)
{
    (void)sig;
    siglongjmp(no_civac, 1);
}

/* A kernel may trap cache maintenance from user space; then the samples can be stale. */
static __attribute__((noinline)) void try_civac(void)
{
    signal(SIGILL, on_sigill);

    if (sigsetjmp(no_civac, 1)) {
        have_civac = false;
        fprintf(stderr, "dc civac isn't allowed here: samples may be stale\n");
    } else if (nbufs) {
        refetch(bufs[0].map);
    }

    signal(SIGILL, SIG_DFL);
}

static pid_t find_xrservice(void)
{
    DIR *d = opendir("/proc");
    struct dirent *e;
    pid_t found = 0;

    while (d && !found && (e = readdir(d))) {

        if (e->d_name[0] < '0' || e->d_name[0] > '9')
            continue;

        char path[288], buf[512] = { 0 };
        snprintf(path, sizeof(path), "/proc/%s/cmdline", e->d_name);

        FILE *f = fopen(path, "rb");

        if (!f)
            continue;

        size_t got = fread(buf, 1, sizeof(buf) - 1, f);
        fclose(f);

        const char *base = strrchr(buf, '/');
        base = base ? base + 1 : buf;

        if (got && !strcmp(base, "XRService"))
            found = (pid_t)atoi(e->d_name);
    }

    if (d)
        closedir(d);

    return found;
}

static bool dmabuf_info(pid_t pid, int fd, buf_t *b)
{
    char path[64], line[256];
    snprintf(path, sizeof(path), "/proc/%d/fdinfo/%d", pid, fd);

    FILE *f = fopen(path, "r");

    if (!f)
        return false;

    unsigned long long v;

    while (fgets(line, sizeof(line), f)) {
        if (sscanf(line, "size: %llu", &v) == 1)
            b->size = (size_t)v;
        else if (sscanf(line, "ino: %llu", &v) == 1)
            b->ino = (unsigned long)v;
        else
            sscanf(line, "exp_name: %31s", b->exporter);
    }

    fclose(f);

    return b->size > 0;
}

/* Every DMA-BUF of at least min_bytes that XRService holds, once each, mapped read-only. */
static void borrow_buffers(pid_t pid, int pidfd, size_t min_bytes)
{
    char dirpath[64];
    snprintf(dirpath, sizeof(dirpath), "/proc/%d/fd", pid);

    DIR *d = opendir(dirpath);

    if (!d)
        die("opendir(%s): %s", dirpath, strerror(errno));

    struct dirent *e;

    while ((e = readdir(d)) && nbufs < MAX_BUFS) {

        if (e->d_name[0] < '0' || e->d_name[0] > '9')
            continue;

        char link[400], target[256];
        snprintf(link, sizeof(link), "%s/%s", dirpath, e->d_name);

        ssize_t n = readlink(link, target, sizeof(target) - 1);

        if (n < 0)
            continue;

        target[n] = 0;

        if (!strstr(target, "dmabuf"))
            continue;

        buf_t b;
        memset(&b, 0, sizeof(b));
        b.xfd = atoi(e->d_name);

        if (!dmabuf_info(pid, b.xfd, &b) || b.size < min_bytes)
            continue;

        bool seen = false;

        for (int i = 0; i < nbufs; i++)
            seen |= bufs[i].ino == b.ino;

        if (seen)
            continue;

        int fd = (int)syscall(SYS_pidfd_getfd, pidfd, b.xfd, 0u);

        if (fd < 0) {
            fprintf(stderr, "pidfd_getfd(%d): %s\n", b.xfd, strerror(errno));
            continue;
        }

        void *m = mmap(NULL, b.size, PROT_READ, MAP_SHARED, fd, 0);

        close(fd);  /* the mapping keeps the buffer */

        if (m == MAP_FAILED) {
            fprintf(stderr, "mmap(xfd %d, %zu bytes, %s): %s\n", b.xfd, b.size, b.exporter, strerror(errno));
            continue;
        }

        b.map = m;
        bufs[nbufs++] = b;
    }

    closedir(d);
}

static int by_size_then_fd(const void *a, const void *b)
{
    const buf_t *x = a, *y = b;

    if (x->size != y->size)
        return x->size < y->size ? -1 : 1;

    return x->xfd - y->xfd;
}

static size_t sample_offset(const buf_t *b, double frac, int word)
{
    size_t off = ((size_t)(frac * (double)b->size) + (size_t)word * 1024) & ~(size_t)63;

    return off + 8 <= b->size ? off : b->size - 64;
}

/* Sample one half (0 top, 1 bottom) of a buffer; true if any word differs from the last look. */
static bool sample(buf_t *b, int half)
{
    const double *frac = half ? BOTTOM : TOP;
    bool changed = false;

    for (int f = 0; f < NFRAC; f++) {
        for (int w = 0; w < NWORD; w++) {

            const uint8_t *p = b->map + sample_offset(b, frac[f], w);
            uint64_t v;

            refetch(p);
            memcpy(&v, p, 8);

            changed |= v != b->last[half][f * NWORD + w];
            b->last[half][f * NWORD + w] = v;
        }
    }

    return changed;
}

static void on_dqbuf(void *ctx, const tp_sample_t *s)
{
    (void)ctx;

    if (ndqs >= MAX_DQ)
        return;

    dqs[ndqs++] = (dq_t){ s->time, (int)tp_get(s->ev, f_minor, s->raw, s->rawlen),
                          (int)tp_get(s->ev, f_index, s->raw, s->rawlen),
                          (uint32_t)tp_get(s->ev, f_seq, s->raw, s->rawlen) };
}

static void drop_root(void)
{
    const char *su = getenv("SUDO_UID"), *sg = getenv("SUDO_GID");

    if (!su || !sg || atoi(su) == 0)
        die("run it with sudo from your own account: it won't write files as root");

    uid_t uid = (uid_t)atoi(su);
    gid_t gid = (gid_t)atoi(sg);

    if (setgroups(0, NULL) < 0 || setresgid(gid, gid, gid) < 0 || setresuid(uid, uid, uid) < 0)
        die("dropping root: %s", strerror(errno));

    if (setuid(0) == 0 || geteuid() == 0)
        die("dropping root failed");

    prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0);
}

/* /dev/videoN for a video device's minor, as the tracepoint reports it; -1 if none. */
static int node_of_minor(int minor)
{
    for (int n = 0; n < 64; n++) {

        char path[32];
        struct stat st;
        snprintf(path, sizeof(path), "/dev/video%d", n);

        if (stat(path, &st) == 0 && (int)minor(st.st_rdev) == minor)
            return n;
    }

    return -1;
}

static double rate(const uint64_t *t, int n)
{
    return n > 1 ? (double)(n - 1) * 1e9 / (double)(t[n - 1] - t[0]) : 0.0;
}

static void report(FILE *f, uint64_t t0, double seconds)
{
    fprintf(f, "# v4l2_dqbuf events by video device\n");

    for (int minor = 0; minor < 256; minor++) {

        int n = 0, maxindex = -1;
        uint64_t first = 0, last = 0;

        for (int i = 0; i < ndqs; i++) {
            if (dqs[i].minor != minor)
                continue;
            if (!n++)
                first = dqs[i].time;
            last = dqs[i].time;
            if (dqs[i].index > maxindex)
                maxindex = dqs[i].index;
        }

        if (n)
            fprintf(f, "video%-3d minor %-3d %5d events  %6.2f a second  indices 0-%d\n", node_of_minor(minor), minor,
                    n, n > 1 ? (double)(n - 1) * 1e9 / (double)(last - first) : 0.0, maxindex);
    }

    fprintf(f, "\n# buffers: changes a second over %.1f s, at the top and near the end of the image\n", seconds);

    for (int i = 0; i < nbufs; i++) {

        buf_t *b = &bufs[i];

        fprintf(f, "buf %-3d xfd %-5d %9zu bytes %-8s top %4d (%6.2f/s)  bottom %4d (%6.2f/s)\n", i, b->xfd, b->size,
                b->exporter, b->nchanged[0], rate(b->changed[0], b->nchanged[0]), b->nchanged[1],
                rate(b->changed[1], b->nchanged[1]));
    }

    fprintf(f, "\n# timeline, ms since the start: dq VIDEO INDEX SEQ, and top/bottom BUF\n");

    /* merge the two kinds of event by time: few enough to do the slow way */
    int di = 0, pos[MAX_BUFS][2];

    memset(pos, 0, sizeof(pos));

    for (;;) {

        uint64_t best = di < ndqs ? dqs[di].time : UINT64_MAX;
        int bb = -1, bh = 0;

        for (int i = 0; i < nbufs; i++)
            for (int h = 0; h < 2; h++)
                if (pos[i][h] < bufs[i].nchanged[h] && bufs[i].changed[h][pos[i][h]] < best)
                    best = bufs[i].changed[h][pos[i][h]], bb = i, bh = h;

        if (best == UINT64_MAX)
            break;

        double ms = ((double)best - (double)t0) / 1e6;

        if (bb < 0) {
            fprintf(f, "%9.3f dq video%d %d %u\n", ms, node_of_minor(dqs[di].minor), dqs[di].index, dqs[di].seq);
            di++;
        } else {
            fprintf(f, "%9.3f %s %d (%zu)\n", ms, bh ? "bottom" : "top", bb, bufs[bb].size);
            pos[bb][bh]++;
        }
    }
}

static void save(const char *dir, int i)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/buf-%03d-%zu.raw", dir, i, bufs[i].size);

    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);

    if (fd < 0) {
        fprintf(stderr, "%s: %s\n", path, strerror(errno));
        return;
    }

    for (size_t done = 0; done < bufs[i].size;) {

        ssize_t n = write(fd, bufs[i].map + done, bufs[i].size - done);

        if (n <= 0) {
            fprintf(stderr, "%s: %s\n", path, strerror(errno));
            break;
        }

        done += (size_t)n;
    }

    close(fd);
}

static void no_event(void *ctx, const tp_sample_t *s)
{
    (void)ctx;
    (void)s;
}

/*
 * The colour cameras pause while Room View isn't showing, and every camera does while the headset
 * is off. Wait, looking 20 times a second, until an image-sized buffer changes, then settle_s more
 * so the cameras are up to speed. False if none changed in wait_s.
 */
static bool wait_for_images(tp_t *tp, double wait_s, double settle_s, double min_bytes, double max_bytes)
{
    uint64_t end = mono_ns() + (uint64_t)(wait_s * 1e9);

    printf("waiting up to %.0f s for the colour cameras\n", wait_s);
    fflush(stdout);

    while (mono_ns() < end) {

        if (tp_poll(tp, 50, no_event, NULL) < 0)
            return false;

        bool changed = false;

        for (int i = 0; i < nbufs; i++)
            if ((double)bufs[i].size >= min_bytes && (double)bufs[i].size <= max_bytes)
                changed |= sample(&bufs[i], 0) | sample(&bufs[i], 1);

        if (!changed)
            continue;

        printf("an image buffer changed; starting in %.0f s\n", settle_s);
        fflush(stdout);

        for (uint64_t until = mono_ns() + (uint64_t)(settle_s * 1e9); mono_ns() < until;)
            if (tp_poll(tp, 50, no_event, NULL) < 0)
                return false;

        for (int i = 0; i < nbufs; i++)
            sample(&bufs[i], 0), sample(&bufs[i], 1);

        return true;
    }

    return false;
}

int main(int argc, char **argv)
{
    double seconds = 3.0, min_mb = 4.0, save_min_mb = 7.0, save_max_mb = 13.0, wait_s = 0.0, settle_s = 5.0;
    const char *out = NULL;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--seconds") && i + 1 < argc)
            seconds = atof(argv[++i]);
        else if (!strcmp(argv[i], "--out") && i + 1 < argc)
            out = argv[++i];
        else if (!strcmp(argv[i], "--min-mb") && i + 1 < argc)
            min_mb = atof(argv[++i]);
        else if (!strcmp(argv[i], "--wait") && i + 1 < argc)
            wait_s = atof(argv[++i]);
        else if (!strcmp(argv[i], "--settle") && i + 1 < argc)
            settle_s = atof(argv[++i]);
        else {
            printf("Usage: sudo %s --out DIR [--seconds S] [--min-mb M] [--wait W [--settle T]]\n"
                   "Watches XRService's DMA-BUFs of M MB (4) and more for S seconds (3), writes DIR/report.txt,\n"
                   "and saves the 7 to 13 MB ones that changed as DIR/buf-N-BYTES.raw.\n"
                   "--wait W: first wait up to W seconds for an image-sized buffer to change (the colour\n"
                   "cameras pause while Room View isn't showing), then T seconds more (5).\n", argv[0]);
            return strcmp(argv[i], "--help") ? 1 : 0;
        }
    }

    if (!out)
        die("--out DIR is required");

    if (geteuid() != 0)
        die("needs root to borrow XRService's buffers: run it with sudo");

    pid_t pid = find_xrservice();

    if (!pid)
        die("XRService isn't running");

    int pidfd = (int)syscall(SYS_pidfd_open, pid, 0u);

    if (pidfd < 0)
        die("pidfd_open(%d): %s", pid, strerror(errno));

    borrow_buffers(pid, pidfd, (size_t)(min_mb * 1e6));
    qsort(bufs, nbufs, sizeof(bufs[0]), by_size_then_fd);

    char err[512];

    if (!tp_event_load(&ev_dqbuf, "v4l2", "v4l2_dqbuf", err, sizeof(err)))
        die("tracepoint v4l2:v4l2_dqbuf: %s", err);

    f_minor = tp_field(&ev_dqbuf, "minor");
    f_index = tp_field(&ev_dqbuf, "index");
    f_seq   = tp_field(&ev_dqbuf, "sequence");

    if (f_minor < 0 || f_index < 0 || f_seq < 0)
        die("v4l2_dqbuf lacks the minor/index/sequence fields");

    static tp_t tp;
    tp_event_t *evs[1] = { &ev_dqbuf };

    if (!tp_open(&tp, evs, 1, err, sizeof(err)))
        die("%s", err);

    drop_root();

    if (mkdir(out, 0700) < 0 && errno != EEXIST)
        die("mkdir(%s): %s", out, strerror(errno));

    try_civac();

    printf("XRService pid %d, %d buffers of %.0f MB and more, watching for %.1f s\n", pid, nbufs, min_mb, seconds);
    fflush(stdout);

    for (int i = 0; i < nbufs; i++)
        sample(&bufs[i], 0), sample(&bufs[i], 1);

    if (wait_s > 0 && !wait_for_images(&tp, wait_s, settle_s, save_min_mb * 1e6, save_max_mb * 1e6))
        die("no image-sized buffer changed in %.0f s: the colour cameras never ran", wait_s);

    uint64_t t0 = mono_ns(), end = t0 + (uint64_t)(seconds * 1e9);

    for (uint64_t now = t0; now < end; now = mono_ns()) {

        if (tp_poll(&tp, 1, on_dqbuf, NULL) < 0)
            break;

        now = mono_ns();

        for (int i = 0; i < nbufs; i++)
            for (int h = 0; h < 2; h++)
                if (sample(&bufs[i], h) && bufs[i].nchanged[h] < MAX_CHANGES)
                    bufs[i].changed[h][bufs[i].nchanged[h]++] = now;
    }

    tp_close(&tp);

    char path[512];
    snprintf(path, sizeof(path), "%s/report.txt", out);

    FILE *f = fopen(path, "w");

    if (!f)
        die("%s: %s", path, strerror(errno));

    report(f, t0, seconds);
    fclose(f);

    int saved = 0;

    for (int i = 0; i < nbufs; i++) {
        if ((double)bufs[i].size >= save_min_mb * 1e6 && (double)bufs[i].size <= save_max_mb * 1e6 &&
            bufs[i].nchanged[0] + bufs[i].nchanged[1] > 0) {
            save(out, i);
            saved++;
        }
    }

    printf("%s written, %d buffers saved, %llu tracepoint samples lost\n", path, saved, (unsigned long long)tp.lost);

    return 0;
}
