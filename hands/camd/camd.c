/*
 * ft-camd - publish the headset's IR camera frames to unprivileged trackers.
 *
 * Privileged only while it sets up:
 *   1. finds the mono tracking cameras and XRService's buffer queues (xrcams.c), once
 *      XRService has opened all four (camstart.c: it opens them one after another),
 *   2. borrows those buffers read-only with pidfd_getfd (the colour cameras' from whichever
 *      process has them: XRService, or an app that took them from it, such as Arcturus Camera
 *      Control for its own colour Room View; xr_color_holder),
 *   3. opens the v4l2_dqbuf tracepoint (tp.c).
 * Then it gives up its privileges for good, creates the frame ring in the
 * user's runtime folder (/run/user/UID/frametop-hands/cam-ring, fhring.h), learns
 * which buffer holds which V4L2 index, and copies each complete bright frame
 * into the ring. It exits when XRService exits, closes a camera's node (xrclose.h: letting go of
 * its buffers at once), reallocates its buffers or moves a camera to another device (SILENT_S);
 * start it again (or let systemd) to re-attach.
 *
 * XRService itself runs as the same user. The privileges are needed only
 * because ptrace_scope=1 limits pidfd_getfd to CAP_SYS_PTRACE, and the
 * tracepoints need CAP_PERFMON and CAP_DAC_READ_SEARCH (their format files are
 * root-only). They come from file capabilities (hands/run.sh install sets
 * them, and ft-camd then runs as a user service), or from starting it with
 * sudo (it then drops to the user who ran sudo). Nothing is read from the
 * ring's readers.
 *
 * Build: hands/build.sh (it runs on the host: linked statically)
 */

#define _GNU_SOURCE

#include "../../conf/ft_conf.h"
#include "camstart.h"
#include "colorlate.h"
#include "colorpic.h"
#include "fhring.h"
#include "tp.h"
#include "xrcams.h"
#include "xrclose.h"

#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <linux/capability.h>
#include <linux/dma-buf.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#ifndef SYS_pidfd_open
#define SYS_pidfd_open 434
#endif

#ifndef SYS_pidfd_getfd
#define SYS_pidfd_getfd 438
#endif

#ifndef CAP_PERFMON
#define CAP_PERFMON 38
#endif

#define MAX_CAMS    FH_RING_MAX_CAMS
#define MAX_SLOTS   64
#define MAX_INDEX   32
#define NSAMP      512
#define STALE_RELEARN 30    /* consecutive unchanged frames: the mapping changed      */
#define MAX_RELEARNS  5     /* then assume XRService has new buffers, and exit        */
#define MAX_LEARN_RESETS 6  /* "still learning" this often (~30 s): look at XRService again */
/*
 * A mono camera that has delivered frames and then stays silent for SILENT_S while another
 * keeps going: XRService has moved it to another device. Unplugging or plugging in the colour
 * module does that (the side pair goes between video9/13 and video0/3, seen 2026-10-12): the
 * old device just stops, nothing gets reallocated, and ft-camd would publish two dead cameras
 * for as long as it runs. It exits instead (status 4), so systemd starts it on the new devices.
 * The cameras all stop together when the headset is taken off; that isn't this. Nor is one that
 * starts later than the others when it goes back on (seen 2026-10-13: video13 just behind, then
 * video0 over 3 s behind): for RESUME_GRACE_S after the cameras start again, a camera may stay
 * silent. One the module moved while the headset was off is caught after that.
 */
#define SILENT_S      3
#define RESUME_GRACE_S 10
#define FORMAT_ASK_NS 100000000ull  /* a node is asked its format only this soon after a frame of its (format_moved) */
/*
 * The color cameras' buffers are mapped as VIDIOC_QUERYBUF names them, as camrec/grab does,
 * or the camera is left out: nothing is learned. Learning took a frame for stale whenever its
 * last rows hadn't changed, and a half-size picture's never do (colorpic.h), so until
 * 2026-12-08 the colour cameras went stale and were paused for as long as the headset was
 * worn. The tracepoint names the buffer XRService was just handed, and that is the picture.
 */

typedef struct {
    xr_camera_t    *cam;
    xr_layout_t     lay;
    size_t          need;               /* bytes of plane 0 holding the image */
    char            slug[32];

    /* candidate buffers, in XRService allocation order */
    int             nslots;
    int             slot_group[MAX_SLOTS];
    int             slot_pos[MAX_SLOTS];
    int             fd[MAX_SLOTS];      /* kept for DMA_BUF_IOCTL_SYNC       */
    const uint8_t  *map[MAX_SLOTS];
    size_t          mapsz[MAX_SLOTS];
    uint64_t        samp[MAX_SLOTS][NSAMP];

    /* index -> buffer learning */
    int             votes[MAX_INDEX][MAX_SLOTS];
    int             nobs[MAX_INDEX];
    int             maxindex;
    int             learn_events;
    bool            mapped;
    int             slot_of[MAX_INDEX]; /* buffer holding each V4L2 index     */
    int             relearns;
    bool            shared;             /* its buffers sit among another camera's  */
    bool            exact;              /* its own run, bound to indices by VIDIOC_QUERYBUF */
    bool            each;               /* mapped one by one (resolve_each)        */
    bool            queried;            /* each index's buffer named by VIDIOC_QUERYBUF (map_queried) */
    int             unchanged_run;      /* queried: frames in a row whose buffer didn't change */
    int             learn_resets;       /* "still learning" since it was last mapped */

    double          recent[8];          /* means of the last frames, for dark detection */
    int             nrecent;
    int             stale_run;
    uint64_t        hist[2][NSAMP];     /* samples of its last two frames (bright and dark) */

    fh_ring_cam_t  *rc;
    uint8_t        *ring_slots;
    uint64_t        frame_no;
    fh_ring_cam_t  *rc_dark;            /* --with-dark: its near-black frames */
    bool            color;              /* Arcturus color: NV12, downscaled, published */
    bool            other;              /* ... borrowed from the app that took them from XRService (holder) */
    colorpic_t      pic;                /* ... what its buffers hold (colorpic.h)     */
    unsigned        out_w, out_h;       /* image size in the ring                     */
    uint64_t        last_pub_ns;        /* --color-fps pacing                         */
    uint64_t        paced, undecided;   /* color frames skipped: pacing, what the buffers hold not known yet */
    uint64_t        idled;              /* mono frames skipped while ft-hands is parked (hands_want) */
    uint8_t        *ring_dark;
    uint64_t        dark_no;

    uint64_t        events, bright, dark, stale, torn, repairs;
    uint64_t        sync_ns, copy_ns, nsync;    /* cost of cache sync and copy */
    uint64_t        last_bright;        /* for the status line */
    uint64_t        last_event_ns;      /* its last v4l2_dqbuf, 0 before the first (see SILENT_S) */
} cam_t;

static cam_t       cams[MAX_CAMS];
static uint64_t    filled[XR_MAX_GROUPS][XR_MAX_RUNBUFS];   /* when each buffer last held a frame */
static uint64_t    nfilled;
static int         ncams;
static xr_state_t  xr;
static xr_state_t  holder;          /* another app streaming the colour cameras (xr_color_holder): pid 0 if none */

static tp_event_t  ev_dqbuf;
static int         f_dq_minor, f_dq_index, f_dq_ts, f_dq_seq;

static const char *opt_sensor = "";
static double      opt_dark   = 0.4;
static bool        opt_with_dark;       /* also publish the near-black frames */
static bool        opt_with_color;      /* also publish the Arcturus color cameras */
static unsigned    opt_color_scale = 2; /* ... at 1/N of the sensor's size */
static double      opt_color_fps = 30;  /* ... at most this often */
static double      opt_color_idle = 0;  /* ... and this often while no reader asks for more */
/*
 * The color rate readers ask for (see color_want): ft-hands tracks with the color cameras
 * only in bright light, and ft-handview draws from them only while they see a hand. With
 * nobody asking, no picture is synced or copied.
 */
static double      color_fps = 0;
static colorlate_t late;            /* colour cameras not attached at start (colorlate.h) */
static bool        hands_parked = false;  /* ft-hands is parked: the mono frames aren't copied (hands_want) */
static double      opt_status = 10.0;

static volatile sig_atomic_t stop;

/* ------------------------------------------------------------- utilities */

static void die(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    exit(1);
}

static uint64_t mono_ns(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);

    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static void sample_words(const uint8_t *p, size_t len, uint64_t *out)
{
    size_t step = (len / NSAMP) & ~(size_t)7;

    if (!step)
        step = 8;

    for (int i = 0; i < NSAMP; i++) {

        size_t off = (size_t)i * step;

        if (off + 8 > len)
            off = len - 8;

        memcpy(&out[i], p + off, 8);
    }
}

/* Mean of an 8-bit image from the 4096 bytes already read by sample_words. */
static double sample_mean(const uint64_t *samp)
{
    const uint8_t *p = (const uint8_t *)samp;
    uint64_t sum = 0;

    for (size_t i = 0; i < NSAMP * 8; i++)
        sum += p[i];

    return (double)sum / (NSAMP * 8);
}

/* Make the CPU's view of a camera buffer current; harmless if it already is. */
static void buf_sync(int fd, uint64_t flags)
{
    struct dma_buf_sync s = { .flags = flags | DMA_BUF_SYNC_READ };

    if (fd >= 0)
        ioctl(fd, DMA_BUF_IOCTL_SYNC, &s);
}

static cam_t *cam_by_minor(int64_t minor)
{
    for (int i = 0; i < ncams; i++)
        if ((int64_t)cams[i].cam->minor == minor)
            return &cams[i];

    return NULL;
}

/* ---------------------------------------------------------------- setup */

/* Borrows XRService's buffer xfd and maps it read-only as the camera's next slot. */
static bool add_slot(cam_t *c, int pidfd, int xfd, size_t size, int group, int pos)
{
    int fd = (int)syscall(SYS_pidfd_getfd, pidfd, xfd, 0u);

    if (fd < 0) {
        fprintf(stderr, "pidfd_getfd(%d): %s\n", xfd, strerror(errno));
        return false;
    }

    void *m = mmap(NULL, size, PROT_READ, MAP_SHARED, fd, 0);

    if (m == MAP_FAILED) {
        fprintf(stderr, "mmap(xfd %d): %s\n", xfd, strerror(errno));
        close(fd);
        return false;
    }

    int s = c->nslots++;
    c->slot_group[s] = group;
    c->slot_pos[s]   = pos;
    c->fd[s]         = fd;
    c->map[s]        = m;
    c->mapsz[s]      = size;

    sample_words(c->map[s], c->need, c->samp[s]);
    return true;
}

/*
 * XRService holds two descriptors for each camera buffer: the one it queues, and another of the
 * same memory further along the same run (measured 2026-12-07 with the colour module in: index
 * k's buffer and the one 15 past it held the same bytes, in all four mono runs). Change votes
 * can't tell the two apart. resolve_each sees a tie at every index and gives up, and
 * resolve_block can land a block one off (index 0 on index 15's twin, put right frame after
 * frame by find_fresh). Through the ISP (colour module out), with the dark frames all zeros,
 * neither mapped the side cameras at all: on 2026-12-07 they stayed "still learning" until the
 * module went back in. VIDIOC_QUERYBUF names each index's buffer outright, so where it names
 * all of them, they're mapped as named and nothing is learned. Its buffers are its own, so
 * frames are told bright from dark by their pixels (resolve_each's exact case).
 */
static bool map_queried(cam_t *c, int pidfd)
{
    const xr_camera_t *cam = c->cam;

    for (int k = 0; k < cam->nqbuf; k++)
        if (!add_slot(c, pidfd, cam->qbuf_xfd[k], cam->qbuf_size[k], -1, k)) {
            for (int s = 0; s < c->nslots; s++)
                munmap((void *)c->map[s], c->mapsz[s]), close(c->fd[s]);
            c->nslots = 0;
            return false;
        }

    for (int k = 0; k < cam->nqbuf; k++)
        c->slot_of[k] = k;

    c->maxindex = cam->nqbuf - 1;
    c->mapped = c->exact = c->each = c->queried = true;
    return true;
}

/* Every buffer borrowed from XRService, unmapped and closed (they would be at exit too: this is sooner). */
static void release_buffers(void)
{
    for (int i = 0; i < ncams; i++) {
        cam_t *c = &cams[i];
        for (int s = 0; s < c->nslots; s++)
            munmap((void *)c->map[s], c->mapsz[s]), close(c->fd[s]);
        c->nslots = 0;
    }
}

/*
 * Our own handle on a camera's node, for one question (VIDIOC_QUERYBUF, VIDIOC_G_FMT), closed
 * again at once. ft-camd used to keep one per camera for as long as it ran. XRService closes
 * and opens its cameras again whenever the colour cameras change hands (the module plugged in
 * or out, or another app taking them for black-and-white Room View), and of those restarts in
 * two days' logs (2026-12-07 and 08) the upper pair came back in step with the side pair 7
 * times of 7 with no ft-camd attached and 8 times of 23 with one ("Set upper camera driver not
 * in-sync", for good). The likely reason, not proven: with a handle of ours still open,
 * XRService's close wasn't the device's last, so the sensor never powered down between the two.
 * hands/ft-camwatch logs how each restart comes back and whether ft-camd ran. The nodes are the
 * user's to open (group video), so this works after the privileges are gone.
 */
static int node_open(const cam_t *c)
{
    return open(c->cam->path, O_RDWR | O_CLOEXEC | O_NONBLOCK);
}

/*
 * Candidate buffers for a camera: the queues xr_group_serves gives it (xrcams.h). False for a
 * colour camera whose buffers VIDIOC_QUERYBUF doesn't name: it's left out.
 */
static bool setup_camera(cam_t *c, xr_camera_t *cam, int pidfd)
{
    memset(c, 0, sizeof(*c));
    c->cam  = cam;
    xr_camera_layout(cam, &c->lay);
    c->color = c->lay.fmt == XR_FMT_NV12_WIDE;
    c->need = (size_t)c->lay.pitch * c->lay.rows;
    c->out_w = c->color ? c->lay.width / opt_color_scale : c->lay.width;
    c->out_h = c->color ? c->lay.height / opt_color_scale : c->lay.height;
    if (c->color)
        colorpic_init(&c->pic, c->lay.width, c->lay.height, c->lay.pitch);

    char sensor[XR_SENSOR_LEN];
    xr_slugify(cam->sensor, sensor, sizeof(sensor));
    snprintf(c->slug, sizeof(c->slug), "%.20s_video%d", sensor, cam->node);

    if (cam->nqbuf <= MAX_INDEX && xr_camera_queried(cam, c->need) && map_queried(c, pidfd)) {
        printf("  %-24s %-12s %ux%u pitch %u, %d buffers named by VIDIOC_QUERYBUF, mapped as named\n", c->slug,
               cam->path, c->lay.width, c->lay.height, c->lay.pitch, c->nslots);
        return true;
    }

    if (c->color) {
        printf("  %-24s %-12s VIDIOC_QUERYBUF doesn't name its buffers: left out\n", c->slug, cam->path);
        return false;
    }

    bool exact = false;
    bool own = xr_camera_owns(&xr, cam, c->need, &exact);
    c->exact = own && exact;

    for (int g = 0; g < xr.ngroups; g++) {

        xr_group_t *grp = &xr.groups[g];

        if (!xr_group_serves(&xr, grp, cam, c->need))
            continue;

        for (int b = 0; b < grp->nbufs && c->nslots < MAX_SLOTS; b++)
            add_slot(c, pidfd, grp->buf[b].xfd, grp->buf[b].size, g, b);
    }

    printf("  %-24s %-12s %ux%u pitch %u, %d candidate buffers%s\n", c->slug, cam->path,
           c->lay.width, c->lay.height, c->lay.pitch, c->nslots,
           !own ? " (shared run)" : exact ? ", bound by VIDIOC_QUERYBUF" : ", bound by open order");
    return true;
}

/* ------------------------------------------------------ index -> buffer */

/*
 * Every buffer that changed (about as much as the most-changed one) since this
 * camera's previous frame gets a vote for the V4L2 index just completed.
 *
 * XRService queues each index with the same buffer every time, but which
 * buffer depends on how it (re)started streaming. Right after allocation it is
 * allocation order, so a camera's buffers are a contiguous block (slot = base +
 * index, bases at multiples of the queue depth); that is the only way to tell
 * apart two cameras sharing one run, since their frames land at the same time.
 * After a restart the order is shuffled; a camera with its own run is then
 * mapped index by index.
 */
static bool resolve_block(cam_t *c)
{
    int depth = c->maxindex + 1;
    int best = -1;
    double s1 = -1, s2 = -1;

    for (int b = 0; b < c->nslots; b++) {

        if (c->slot_pos[b] % depth)
            continue;

        if (b + depth > c->nslots || c->slot_group[b + depth - 1] != c->slot_group[b])
            continue;

        int hit = 0, obs = 0;

        for (int i = 0; i < depth; i++) {
            hit += c->votes[i][b + i] < c->nobs[i] ? c->votes[i][b + i] : c->nobs[i];
            obs += c->nobs[i];
        }

        double score = obs ? (double)hit / obs : 0;

        if (score > s1) {
            s2 = s1; s1 = score; best = b;
        } else if (score > s2) {
            s2 = score;
        }
    }

    if (s2 < 0)
        s2 = 0;

    if (best < 0 || s1 < 0.8 || s1 - s2 < 0.3)
        return false;

    for (int i = 0; i < depth; i++)
        c->slot_of[i] = best + i;

    printf("%s: queue depth %d, buffers %d-%d in order (score %.2f vs %.2f)\n", c->slug, depth, best,
           best + depth - 1, s1, s2);
    return true;
}

/*
 * Through the ISP (no colour module), the near-black exposures come out all zeros,
 * the same every time, so their dequeues change no buffer and get no votes. Such
 * an index is left unmapped (slot -1): on_frame counts its frames as dark without
 * reading them. Most of a camera's indices silent means it isn't streaming yet.
 *
 * Which indices are the dark ones doesn't stay put, though: measured 2026-10-13 with
 * the headset worn, the bright half moved to other indices every few seconds. With a
 * fixed split, bright frames landing on a silent index were dropped unread, and
 * find_fresh then published them at the next dequeue under that frame's timestamp,
 * 8 ms late. The side cameras lost about 4 of 10 sets with the upper ones, tracking
 * ran at half rate with 3x the stereo error. So a camera whose buffers are bound by
 * VIDIOC_QUERYBUF maps its silent indices to their own buffers too, and on_frame
 * tells bright from dark by each frame's pixels, as for the upper cameras.
 */
static bool resolve_each(cam_t *c)
{
    int depth = c->maxindex + 1, silent = 0;
    bool taken[MAX_SLOTS] = { false };

    for (int i = 0; i < depth; i++) {

        int best = -1, v1 = 0, v2 = 0;

        for (int s = 0; s < c->nslots; s++) {
            if (c->votes[i][s] > v1) {
                v2 = v1; v1 = c->votes[i][s]; best = s;
            } else if (c->votes[i][s] > v2) {
                v2 = c->votes[i][s];
            }
        }

        if (c->nobs[i] >= 3 && v1 <= 0.2 * c->nobs[i]) {
            c->slot_of[i] = -1;
            silent++;
            continue;
        }

        if (c->nobs[i] < 3 || best < 0 || taken[best] || v1 < 0.8 * c->nobs[i] || v2 > 0.3 * c->nobs[i])
            return false;

        taken[best] = true;
        c->slot_of[i] = best;
    }

    if (silent * 2 > depth)
        return false;

    for (int i = 0; i < depth && c->exact; i++)    /* see above: silent indices get their own buffers */
        for (int s = 0; s < c->nslots && c->slot_of[i] < 0; s++)
            if (c->slot_pos[s] == i && !taken[s])
                taken[s] = true, c->slot_of[i] = s, silent--;

    printf("%s: queue depth %d, buffers mapped one by one:", c->slug, depth);
    for (int i = 0; i < depth; i++)
        c->slot_of[i] < 0 ? printf(" -") : printf(" %d", c->slot_of[i]);
    if (silent)
        printf(" (- : %d indices whose frames are all zeros, skipped as dark)", silent);
    else if (c->exact)
        printf(" (bright and dark told apart frame by frame)");
    printf("\n");
    return true;
}

static void reset_learning(cam_t *c)
{
    memset(c->votes, 0, sizeof(c->votes));
    memset(c->nobs, 0, sizeof(c->nobs));
    c->maxindex     = 0;
    c->learn_events = 0;
    c->mapped       = false;
}

static void resolve_map(cam_t *c)
{
    int depth = c->maxindex + 1;
    bool shared = c->slot_group[0] != c->slot_group[c->nslots - 1] || c->nslots > depth;

    /* a shuffled shared run can't be split by change votes alone */
    c->shared = shared;
    c->each   = false;
    c->mapped = resolve_block(c) || (!shared && (c->each = resolve_each(c)));

    if (c->mapped) {
        c->learn_resets = 0;
        fflush(stdout);
    } else if (c->learn_events > 20 * depth) {
        /*
         * Discovery can catch XRService halfway through moving its cameras (colour module
         * plugged in or out): runs of 12 and 64 buffers where each camera has 32, which no
         * amount of learning maps (on 2026-12-07 a side camera stayed this way for an hour).
         * A mono camera gives it about 30 s, then ft-camd exits and looks again.
         */
        if (++c->learn_resets >= MAX_LEARN_RESETS) {
            fprintf(stderr, "%s: still can't tell which buffers are this camera's; exiting to look at "
                    "XRService's buffers again\n", c->slug);
            exit(3);
        }
        fprintf(stderr, "%s: can't tell which buffers are this camera's yet; still learning\n", c->slug);
        reset_learning(c);
    }
}

static void learn(cam_t *c, int index)
{
    static uint64_t cur[NSAMP];
    int changed[MAX_SLOTS], maxc = 0;

    for (int s = 0; s < c->nslots; s++) {

        sample_words(c->map[s], c->need, cur);

        changed[s] = 0;

        for (int i = 0; i < NSAMP; i++)
            changed[s] += cur[i] != c->samp[s][i];

        memcpy(c->samp[s], cur, sizeof(cur));

        if (changed[s] > maxc)
            maxc = changed[s];
    }

    c->nobs[index]++;
    c->learn_events++;

    if (index > c->maxindex)
        c->maxindex = index;

    if (maxc >= NSAMP / 50)
        for (int s = 0; s < c->nslots; s++)
            if (changed[s] * 2 >= maxc)
                c->votes[index][s]++;

    if (c->learn_events >= 24 && c->learn_events >= 3 * (c->maxindex + 1))
        resolve_map(c);
}

/*
 * A frame is complete in a buffer when its samples changed since we last saw
 * that buffer, down to the bottom rows (a buffer still being written has an
 * unchanged tail).
 */
static bool fresh(const uint64_t *cur, const uint64_t *old, int *nchanged)
{
    int n = 0, tail = 0;

    for (int i = 0; i < NSAMP; i++) {
        bool ch = cur[i] != old[i];
        n += ch;
        tail += ch && i >= NSAMP - NSAMP / 8;
    }

    *nchanged = n;
    return tail > 0;
}

/* How different two sets of samples are: mean absolute difference per byte. */
static double sample_distance(const uint64_t *a, const uint64_t *b)
{
    const uint8_t *x = (const uint8_t *)a, *y = (const uint8_t *)b;
    uint64_t sum = 0;

    for (size_t i = 0; i < NSAMP * 8; i++)
        sum += (uint64_t)abs((int)x[i] - (int)y[i]);

    return (double)sum / (NSAMP * 8);
}

/*
 * A queried camera (map_queried) learned nothing, so a buffer that stops changing may be its
 * frames all being zeros (the ISP's dark ones, or a covered lens), or XRService queueing other
 * buffers now. VIDIOC_QUERYBUF tells which: if it names others, ft-camd exits and starts on them.
 */
static void requery_or_exit(cam_t *c, const char *why)
{
    int fd = node_open(c);

    if (fd < 0) {           /* can't ask (the node went, or isn't ours to open): the other checks still watch it */
        static bool said;
        if (!said)
            fprintf(stderr, "%s: %s, and %s can't be asked which buffers it has: %s\n", c->slug, why,
                    c->cam->path, strerror(errno));
        said = true;
        return;
    }

    bool same = xr_camera_requery(fd, c->cam);

    close(fd);
    if (same)
        return;

    fprintf(stderr, "%s: %s, and VIDIOC_QUERYBUF names other buffers now: %s has new ones; exiting\n",
            c->slug, why, c->other ? "the app holding it" : "XRService");
    exit(3);
}

static uint64_t *filled_at(const cam_t *c, int s)
{
    return &filled[c->slot_group[s]][c->slot_pos[s]];
}

/*
 * XRService mostly queues each index with the same buffer, but not always, and
 * under load the order churns. When the mapped buffer holds no new frame, look
 * for the one that does, starting with the buffers filled longest ago (the
 * likeliest to be next), and remember it for this index. Each probe costs a
 * cache sync of the whole buffer (the camera's DMA isn't cache-coherent), so it
 * stops at the first fresh one. Two cameras sharing a run finish frames at the
 * same moment, so there it takes the fresher of the first two that looks most
 * like this camera's previous frames.
 */
static int find_fresh(cam_t *c, uint64_t *out)
{
    static uint64_t cur[NSAMP];
    int order[MAX_SLOTS], best = -1, nfresh = 0, n;
    double bestd = 1e18;

    for (int s = 0; s < c->nslots; s++)
        order[s] = s;

    for (int i = 1; i < c->nslots; i++)         /* insertion sort, oldest first */
        for (int j = i; j > 0 && *filled_at(c, order[j]) < *filled_at(c, order[j - 1]); j--) {
            int t = order[j]; order[j] = order[j - 1]; order[j - 1] = t;
        }

    for (int k = 0; k < c->nslots; k++) {

        int s = order[k];

        buf_sync(c->fd[s], DMA_BUF_SYNC_START);
        sample_words(c->map[s], c->need, cur);
        buf_sync(c->fd[s], DMA_BUF_SYNC_END);

        if (!fresh(cur, c->samp[s], &n))
            continue;

        double d = c->shared ? fmin(sample_distance(cur, c->hist[0]), sample_distance(cur, c->hist[1])) : 0;

        if (d < bestd) {
            bestd = d;
            best = s;
            memcpy(out, cur, sizeof(cur));
        }

        if (!c->shared || ++nfresh == 2)
            break;
    }

    return best;
}

/* ------------------------------------------------------------- publishing */

/* Copy a frame into ring camera rc (the camera's own, or its dark twin). */
static void publish(cam_t *c, fh_ring_cam_t *rc, uint8_t *slots, uint64_t *frame_no,
                    const uint8_t *src, const uint64_t *before_in,
                    uint32_t seq, uint64_t ts, uint64_t evtime, double mean)
{
    uint64_t n = ++*frame_no;
    fh_ring_slot_t *s = (fh_ring_slot_t *)(slots + (n % rc->nslots) * rc->slot_bytes);
    uint8_t *dst = (uint8_t *)(s + 1);
    static uint64_t before_buf[NSAMP], after[NSAMP];
    const uint64_t *before = before_in;

    __atomic_store_n(&s->seq, 2 * n + 1, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);

    if (!before) {
        sample_words(src, c->need, before_buf);
        before = before_buf;
    }

    if (c->color)
        mean = colorpic_copy(&c->pic, src, opt_color_scale, dst);
    else if (c->lay.pitch == rc->stride && c->lay.width == rc->stride)
        memcpy(dst, src, (size_t)c->lay.height * c->lay.width);
    else
        for (unsigned y = 0; y < c->lay.height; y++)
            memcpy(dst + (size_t)y * rc->stride, src + (size_t)y * c->lay.pitch, c->lay.width);

    sample_words(src, c->need, after);

    if (memcmp(before, after, sizeof(after))) {
        /* XRService re-queued the buffer and the camera overwrote it mid-copy */
        __atomic_store_n(&s->seq, 0, __ATOMIC_RELEASE);
        c->torn++;
        rc->dropped++;
        return;
    }

    s->frame      = n;
    s->capture_ns = ts;
    s->dqbuf_ns   = evtime;
    s->publish_ns = mono_ns();
    s->v4l2_seq   = seq;
    s->mean       = (float)mean;

    __atomic_store_n(&s->seq, 2 * n + 2, __ATOMIC_RELEASE);
    __atomic_store_n(&rc->latest, n, __ATOMIC_RELEASE);
    rc->published++;
}

/*
 * A colour camera's picture. Its buffer is the one the tracepoint named, so nothing is judged
 * fresh or stale: colorpic tells whole pictures from half-size ones, and either goes into the
 * ring once that's known. Pictures that stop changing altogether (the dark does that too) have
 * VIDIOC_QUERYBUF asked whether XRService queues other buffers now.
 */
static void on_color_frame(cam_t *c, int slot, int index, uint32_t seq, uint64_t ts, uint64_t evtime)
{
    uint64_t t0 = mono_ns();

    buf_sync(c->fd[slot], DMA_BUF_SYNC_START);
    c->sync_ns += mono_ns() - t0;
    c->nsync++;
    c->last_pub_ns = evtime;    /* paced from here whether or not it's published */

    int kind = colorpic_look(&c->pic, index, c->map[slot]);

    if (!c->pic.changed) {
        c->stale++;
        c->rc->dropped++;
        if (++c->unchanged_run >= STALE_RELEARN) {
            c->unchanged_run = 0;
            requery_or_exit(c, "pictures unchanged");
        }
    } else if (kind == COLORPIC_UNKNOWN || c->pic.doubt) {
        c->unchanged_run = 0;
        c->undecided++;
        c->rc->dropped++;
    } else {
        uint64_t t1 = mono_ns();

        c->unchanged_run = 0;
        publish(c, c->rc, c->ring_slots, &c->frame_no, c->map[slot], NULL, seq, ts, evtime, 0);
        c->copy_ns += mono_ns() - t1;
        c->bright++;
    }

    buf_sync(c->fd[slot], DMA_BUF_SYNC_END);
}

static void on_frame(cam_t *c, int64_t index, uint32_t seq, uint64_t ts, uint64_t evtime)
{
    c->events++;

    if (index < 0 || index >= MAX_INDEX || c->nslots == 0)
        return;

    if (!c->mapped) {
        learn(c, (int)index);
        return;
    }

    if (hands_parked && !c->color) {    /* nobody tracks: no copies (the colour ones go by who asks: color_want) */
        c->idled++;
        return;
    }

    if (index > c->maxindex) {
        if (c->queried)
            requery_or_exit(c, "a frame at an index VIDIOC_QUERYBUF didn't name");
        else
            reset_learning(c);     /* the queue grew */
        return;
    }

    int slot = c->slot_of[index];

    if (slot < 0) {     /* an index whose frames are all zeros (resolve_each): a dark one */
        c->dark++;
        c->rc->dropped++;
        return;
    }

    /* color runs at 60 fps: skip frames early enough that the asked rate holds, before any sync */
    if (c->color) {
        if (color_fps <= 0 || evtime - c->last_pub_ns < (uint64_t)(1e9 / color_fps) - 3000000)
            c->paced++;
        else
            on_color_frame(c, slot, (int)index, seq, ts, evtime);
        return;
    }

    static uint64_t cur[NSAMP];
    uint64_t t0 = mono_ns();

    buf_sync(c->fd[slot], DMA_BUF_SYNC_START);
    c->sync_ns += mono_ns() - t0;
    c->nsync++;
    sample_words(c->map[slot], c->need, cur);

    int nchanged;
    int found = -1;
    bool is_fresh = fresh(cur, c->samp[slot], &nchanged);

    if (c->each && c->exact && !is_fresh) {
        /* the same all-zero dark frame again (see resolve_each); never another buffer's frame */
        buf_sync(c->fd[slot], DMA_BUF_SYNC_END);
        c->dark++;
        c->rc->dropped++;
        if (c->queried && ++c->unchanged_run >= STALE_RELEARN) {
            c->unchanged_run = 0;
            requery_or_exit(c, "frames unchanged");
        }
        return;
    }

    if (!is_fresh) {
        buf_sync(c->fd[slot], DMA_BUF_SYNC_END);
        found = find_fresh(c, cur);
        if (found >= 0) {
            c->slot_of[index] = slot = found;
            c->repairs++;
            buf_sync(c->fd[slot], DMA_BUF_SYNC_START);
        }
    }

    if (found < 0 && !is_fresh) {
        buf_sync(c->fd[slot], DMA_BUF_SYNC_END);
        c->stale++;
        c->rc->dropped++;
        if (++c->stale_run >= STALE_RELEARN) {
            if (++c->relearns > MAX_RELEARNS) {
                fprintf(stderr, "%s: its buffers keep going stale; XRService must have new ones\n", c->slug);
                exit(3);
            }
            fprintf(stderr, "%s: %d frames in a row unchanged; relearning its buffers\n", c->slug, c->stale_run);
            c->stale_run = 0;
            reset_learning(c);
        }
        return;
    }

    c->stale_run = 0;
    c->unchanged_run = 0;
    memcpy(c->samp[slot], cur, sizeof(cur));
    if (c->shared) {
        memcpy(c->hist[1], c->hist[0], sizeof(cur));
        memcpy(c->hist[0], cur, sizeof(cur));
    }
    if (c->slot_group[slot] >= 0)  /* map_queried's buffers sit in no run; find_fresh never looks at them */
        *filled_at(c, slot) = ++nfilled;

    /*
     * The cameras alternate a normal exposure with a near-black one, so judge
     * each frame against this camera's recent brightest.
     */
    double mean = sample_mean(cur);
    double peak = mean;

    c->recent[c->nrecent++ % 8] = mean;

    for (int i = 0; i < 8 && i < c->nrecent; i++)
        if (c->recent[i] > peak)
            peak = c->recent[i];

    if (mean < opt_dark * peak) {
        c->dark++;
        c->rc->dropped++;
        c->rc->dark_mean = (float)(mean > 0.01 ? mean : 0.01);
        if (c->rc_dark)
            publish(c, c->rc_dark, c->ring_dark, &c->dark_no, c->map[slot], cur, seq, ts, evtime, mean);
    } else {
        c->bright++;
        uint64_t t1 = mono_ns();
        publish(c, c->rc, c->ring_slots, &c->frame_no, c->map[slot], cur, seq, ts, evtime, mean);
        c->copy_ns += mono_ns() - t1;
    }

    buf_sync(c->fd[slot], DMA_BUF_SYNC_END);
}

static void on_sample(void *ctx, const tp_sample_t *s)
{
    (void)ctx;

    cam_t *c = cam_by_minor(tp_get(s->ev, f_dq_minor, s->raw, s->rawlen));

    if (!c) {
        colorlate_frame(&late, tp_get(s->ev, f_dq_minor, s->raw, s->rawlen), (int32_t)s->pid);
    } else {
        c->last_event_ns = mono_ns();
        on_frame(c, tp_get(s->ev, f_dq_index, s->raw, s->rawlen),
                 (uint32_t)tp_get(s->ev, f_dq_seq, s->raw, s->rawlen),
                 (uint64_t)tp_get(s->ev, f_dq_ts, s->raw, s->rawlen), s->time);
    }
}

/* A mono camera gone silent while another runs (see SILENT_S), or NULL. */
static const cam_t *silent_camera(uint64_t now)
{
    static uint64_t running_since;   /* when a camera last started again after none ran */
    uint64_t newest = 0;

    for (int i = 0; i < ncams; i++)
        if (!cams[i].color && cams[i].last_event_ns > newest)
            newest = cams[i].last_event_ns;

    if (!newest || now - newest > 1000000000ull) {
        running_since = 0;
        return NULL;    /* none running: the headset is off or asleep */
    }
    if (!running_since)
        running_since = now;

    if (now - running_since < RESUME_GRACE_S * 1000000000ull)
        return NULL;
    for (int i = 0; i < ncams; i++) {
        const cam_t *c = &cams[i];
        if (!c->color && c->last_event_ns && now - c->last_event_ns > SILENT_S * 1000000000ull)
            return c;
    }
    return NULL;
}

/* ------------------------------------------------------------ ring + user */

/*
 * Ring cameras: every camera (mono and color) at its own index, then with --with-dark a
 * dark twin for each mono camera. Returns how many, with which camera each one shows.
 */
/*
 * A node's format, asked through a handle of our own closed again at once (node_open): 0, or
 * -errno (-ENODEV: the node is gone).
 */
static int node_format(const char *path, unsigned *w, unsigned *h, uint32_t *pix, unsigned *bpl)
{
    int fd = open(path, O_RDWR | O_CLOEXEC | O_NONBLOCK);

    if (fd < 0)
        return -errno;

    struct v4l2_format fmt;

    memset(&fmt, 0, sizeof(fmt));
    fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
    if (ioctl(fd, VIDIOC_G_FMT, &fmt) == 0) {
        *w = fmt.fmt.pix_mp.width, *h = fmt.fmt.pix_mp.height;
        *pix = fmt.fmt.pix_mp.pixelformat, *bpl = fmt.fmt.pix_mp.plane_fmt[0].bytesperline;
        close(fd);
        return 0;
    }
    memset(&fmt, 0, sizeof(fmt));
    fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (ioctl(fd, VIDIOC_G_FMT, &fmt) < 0) {
        int e = -errno;
        close(fd);
        return e;
    }
    *w = fmt.fmt.pix.width, *h = fmt.fmt.pix.height;
    *pix = fmt.fmt.pix.pixelformat, *bpl = fmt.fmt.pix.bytesperline;
    close(fd);
    return 0;
}

/*
 * A camera whose node now has another format: XRService gave the node to another camera.
 * Plugging the colour module in with passthrough working moves the side cameras off the
 * ISP nodes (video0/3) and puts the colour cameras there; the nodes keep streaming, so
 * silent_camera never sees it (2026-10-13: tracker fed 2464x2464 NV12 as side frames).
 */
static const cam_t *format_moved(uint64_t now)
{
    for (int i = 0; i < ncams; i++) {

        const cam_t *c = &cams[i];

        /* Only a node that is streaming: one XRService has closed, or is opening again, is left
         * alone, so nothing of ours is open on it then (node_open). */
        if (!c->last_event_ns || now - c->last_event_ns > FORMAT_ASK_NS)
            continue;

        unsigned w, h, bpl;
        uint32_t pix;
        int got = node_format(c->cam->path, &w, &h, &pix, &bpl);

        if (got == -ENODEV)
            return c;
        if (got < 0)
            continue;

        if (w != c->cam->width || h != c->cam->height || pix != c->cam->pixfmt || bpl != c->cam->bytesperline)
            return c;
    }
    return NULL;
}

/* Whether a camera ft-camd saw at start and left out has other buffers now than it had then. */
static bool has_new_buffers(const char *path)
{
    for (int i = 0; i < xr.ncameras; i++) {
        if (strcmp(xr.cameras[i].path, path))
            continue;
        int fd = open(path, O_RDWR | O_CLOEXEC | O_NONBLOCK);
        if (fd < 0)
            return false;
        bool same = xr_camera_requery(fd, &xr.cameras[i]);
        close(fd);
        return !same;
    }
    return false;
}

/*
 * Colour cameras ft-camd didn't attach at start (colorlate.h): asks the next node that streamed
 * unattached what it is, and reads the settings again. True: exit, so the next ft-camd attaches them.
 */
static void setting(const char *key, char *out, size_t n);

/*
 * Whether another process (pid) streams the colour camera at minor into buffers ft-camd could
 * borrow (xr_color_borrowable, xr_color_holder's test too). Frames it can't borrow mustn't start
 * ft-camd again: that looped (colorlate.h), and so would any other wide NV12 stream.
 */
static bool other_named(pid_t pid, int minor)
{
    static xr_state_t st;
    char err[256];

    if (pid <= 0 || !xr_discover_pid(&st, pid, err, sizeof(err)))
        return false;
    for (int i = 0; i < st.ncameras; i++)
        if ((int)st.cameras[i].minor == minor && xr_color_borrowable(&st.cameras[i]))
            return true;
    return false;
}

static bool color_came(void)
{
    if (!late.allowed || late.attached)
        return false;

    int minor = colorlate_pending(&late);
    if (minor >= 0) {
        char link[128], target[256] = "", path[64];
        snprintf(link, sizeof(link), "/sys/dev/char/81:%d", minor);   /* 81: V4L2's major */
        ssize_t n = readlink(link, target, sizeof(target) - 1);
        const char *base = n > 0 ? (target[n] = 0, strrchr(target, '/')) : NULL;
        unsigned w = 0, h, bpl;
        uint32_t pix = 0;
        bool color = false;
        if (base && snprintf(path, sizeof(path), "/dev%s", base) < (int)sizeof(path) &&
            node_format(path, &w, &h, &pix, &bpl) == 0)
            color = colorlate_is_color(pix, w);
        if (color && late.pid[minor] != (int32_t)xr.pid)
            color = other_named(late.pid[minor], minor);
        colorlate_answer(&late, minor, color);
        if (color && has_new_buffers(path))
            late.changed = true;
    }

    char view_setting[8];
    setting("HANDS_VIEW_COLOR", view_setting, sizeof(view_setting));
    late.wanted_now = colorlate_wanted(view_setting);

    return colorlate_restart(&late);
}

static int ring_layout(int cam_of[], bool dark_of[], int max)
{
    int n = 0;

    for (int i = 0; i < ncams; i++) {
        if (n < max) { cam_of[n] = i; dark_of[n] = false; }
        n++;
    }

    if (opt_with_dark)
        for (int i = 0; i < ncams; i++)
            if (!cams[i].color) {
                if (n < max) { cam_of[n] = i; dark_of[n] = true; }
                n++;
            }

    return n;
}

static char ring_dir[64], ring_file[96];

/*
 * The color rate ft-handview wants, while it draws a hand from the color cameras: a number of
 * frames a second in ring_dir/color-fps.view, rewritten every second. One newer than 3 s holds
 * (up to --color-fps); with none, the color cameras run at --color-idle (0: no pictures are
 * copied at all). Hand tracking never asks: it tracks with the mono cameras alone.
 */
static double color_asked(void)
{
    char path[128], buf[32] = "";
    struct stat st;
    struct timespec now;
    double want = 0;

    snprintf(path, sizeof(path), "%s/color-fps.view", ring_dir);
    clock_gettime(CLOCK_REALTIME, &now);

    if (stat(path, &st) == 0 && now.tv_sec - st.st_mtim.tv_sec <= 3) {
        FILE *f = fopen(path, "r");
        if (f) {
            if (fgets(buf, sizeof(buf), f) && atof(buf) > 0)
                want = atof(buf);
            fclose(f);
        }
    }
    return want;
}

static void color_want(void)
{
    double want = color_asked();

    if (want <= 0)
        want = opt_color_idle;

    if (want > opt_color_fps)
        want = opt_color_fps;

    if (want != color_fps) {
        printf("color cameras: %.0f fps\n", want);
        fflush(stdout);
        color_fps = want;
    }
}

/*
 * Whether ft-hands is parked (hand interaction in VR games, hands/track/main.cpp "Parked"): it writes
 * "0" to ring_dir/hands-want every second while parked. A file newer than 3 s saying 0 stops the mono
 * frames' copies; anything else (no file, a stale one: ft-hands gone) copies them as usual, so other
 * readers of the ring (the hand recorder, ft-cutouts) are never starved by a parked tracker that died.
 */
static void hands_want(void)
{
    char path[128], buf[32] = "";
    struct stat st;
    struct timespec now;
    bool parked = false;

    snprintf(path, sizeof(path), "%s/hands-want", ring_dir);
    clock_gettime(CLOCK_REALTIME, &now);

    if (stat(path, &st) == 0 && now.tv_sec - st.st_mtim.tv_sec <= 3) {
        FILE *f = fopen(path, "r");
        if (f) {
            if (fgets(buf, sizeof(buf), f) && buf[0] == '0')
                parked = true;
            fclose(f);
        }
    }

    if (parked != hands_parked) {
        printf("hand tracking %s: %s the mono cameras' frames\n", parked ? "parked" : "back",
               parked ? "not copying" : "copying");
        fflush(stdout);
        hands_parked = parked;
    }
}

/* A setting from ~/.config/frametop.conf (docs/config.md), or FT_<key> from the environment; "" if unset. */
static void setting(const char *key, char *out, size_t n)
{
    ft_conf_setting(key, out, n);
}

/* A camera's image in the ring: its rows, and for a colour camera the Cb,Cr rows after them. */
static size_t image_bytes(const cam_t *c)
{
    return c->color ? colorpic_bytes(c->out_w, c->out_h) : (size_t)c->out_w * c->out_h;
}

/* Created once privileges are gone, as the user, in a folder only the user can write. */
static uint8_t *ring_create(size_t *len_out)
{
    snprintf(ring_dir, sizeof(ring_dir), "/run/user/%d/frametop-hands", (int)getuid());
    snprintf(ring_file, sizeof(ring_file), "/run/user/%d/" FH_RING_NAME, (int)getuid());

    if (mkdir(ring_dir, 0700) < 0 && errno != EEXIST)
        die("mkdir %s: %s", ring_dir, strerror(errno));

    struct stat st;

    if (lstat(ring_dir, &st) < 0 || !S_ISDIR(st.st_mode) || st.st_uid != getuid() || (st.st_mode & 022))
        die("%s must be a directory owned by uid %d and writable only by it", ring_dir, (int)getuid());

    size_t len = sizeof(fh_ring_hdr_t);
    int cam_of[FH_RING_MAX_CAMS];
    bool dark_of[FH_RING_MAX_CAMS];
    int nring = ring_layout(cam_of, dark_of, FH_RING_MAX_CAMS);

    for (int i = 0; i < nring; i++) {
        cam_t *c = &cams[cam_of[i]];
        len += FH_RING_SLOTS * ((sizeof(fh_ring_slot_t) + image_bytes(c) + 63) & ~(size_t)63);
    }

    if (unlink(ring_file) < 0 && errno != ENOENT)
        die("unlink %s: %s", ring_file, strerror(errno));

    int fd = open(ring_file, O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);

    if (fd < 0)
        die("create %s: %s", ring_file, strerror(errno));

    if (ftruncate(fd, (off_t)len) < 0)
        die("prepare %s: %s", ring_file, strerror(errno));

    uint8_t *m = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);

    if (m == MAP_FAILED)
        die("mmap %s: %s", ring_file, strerror(errno));

    fh_ring_hdr_t *h = (fh_ring_hdr_t *)m;
    size_t off = sizeof(*h);

    for (int i = 0; i < nring; i++) {

        cam_t *c = &cams[cam_of[i]];
        fh_ring_cam_t *rc = &h->cams[i];
        bool dark = dark_of[i];

        snprintf(rc->sensor, sizeof(rc->sensor), "%.31s", c->cam->sensor);
        snprintf(rc->name, sizeof(rc->name), "%.26s%s", c->slug, dark ? "-dark" : "");
        rc->flags       = dark ? FH_CAM_DARK : c->color ? FH_CAM_COLOR : 0;
        rc->node        = c->cam->node;
        rc->format      = c->color ? FH_FMT_NV12 : FH_FMT_GREY8;
        rc->width       = c->out_w;
        rc->height      = c->out_h;
        rc->stride      = c->out_w;
        rc->nslots      = FH_RING_SLOTS;
        rc->slot_offset = off;
        rc->slot_bytes  = (sizeof(fh_ring_slot_t) + image_bytes(c) + 63) & ~(size_t)63;
        off += rc->nslots * rc->slot_bytes;

        if (dark) {
            c->rc_dark   = rc;
            c->ring_dark = m + rc->slot_offset;
        } else {
            c->rc         = rc;
            c->ring_slots = m + rc->slot_offset;
        }
    }

    memcpy(h->magic, FH_RING_MAGIC, 8);
    h->version      = FH_RING_VERSION;
    h->header_bytes = sizeof(*h);
    h->ncams        = (uint32_t)nring;
    h->file_bytes   = len;
    h->writer_pid   = getpid();
    h->heartbeat_ns = mono_ns();

    *len_out = len;
    return m;
}

static void target_user(uid_t *uid, gid_t *gid)
{
    if (!getenv("SUDO_UID") || !getenv("SUDO_GID"))
        die("started as root without sudo: ft-camd drops to the user who ran sudo once set up");

    *uid = (uid_t)atoi(getenv("SUDO_UID"));
    *gid = (gid_t)atoi(getenv("SUDO_GID"));

    if (*uid == 0)
        die("refusing to keep running as root: run it with sudo from your own account");
}

static void drop_root(uid_t uid, gid_t gid)
{
    if (setgroups(0, NULL) < 0 || setresgid(gid, gid, gid) < 0 || setresuid(uid, uid, uid) < 0)
        die("dropping root: %s", strerror(errno));

    if (setuid(0) == 0 || geteuid() == 0)
        die("dropping root failed");

    prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0);
}

/* Started as the user with file capabilities (hands/run.sh install): are they all there? */
static bool have_caps(void)
{
    struct __user_cap_header_struct h = { _LINUX_CAPABILITY_VERSION_3, 0 };
    struct __user_cap_data_struct d[2];

    if (syscall(SYS_capget, &h, d) < 0)
        return false;

    uint64_t eff = d[0].effective | (uint64_t)d[1].effective << 32;
    uint64_t need = 1ull << CAP_SYS_PTRACE | 1ull << CAP_PERFMON | 1ull << CAP_DAC_READ_SEARCH;

    return (eff & need) == need;
}

static void drop_caps(void)
{
    struct __user_cap_header_struct h = { _LINUX_CAPABILITY_VERSION_3, 0 };
    struct __user_cap_data_struct d[2];

    memset(d, 0, sizeof(d));

    if (syscall(SYS_capset, &h, d) < 0)
        die("dropping capabilities: %s", strerror(errno));

    prctl(PR_CAP_AMBIENT, PR_CAP_AMBIENT_CLEAR_ALL, 0, 0, 0);

    if (have_caps())
        die("dropping capabilities failed");

    prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0);
}

/* ------------------------------------------------------------------- main */

static void status(double secs)
{
    printf("[%.0f s]", secs);

    for (int i = 0; i < ncams; i++) {
        cam_t *c = &cams[i];
        if (c->color) {
            const char *kind = c->pic.kind == COLORPIC_WHOLE ? "whole pictures"
                               : c->pic.kind != COLORPIC_HALF ? "pictures not told yet"
                               : c->pic.uv == COLORPIC_UV_UNKNOWN ? "half-size pictures, grey" : "half-size pictures";
            printf("  %s %.1f fps (%s, switched %u, paced %llu undecided %llu unchanged %llu torn %llu, sync %.2f ms copy %.2f ms)",
                   c->slug, (double)(c->bright - c->last_bright) / opt_status, kind, c->pic.switches, (unsigned long long)c->paced,
                   (unsigned long long)c->undecided, (unsigned long long)c->stale, (unsigned long long)c->torn,
                   c->nsync ? c->sync_ns / 1e6 / c->nsync : 0.0, c->bright ? c->copy_ns / 1e6 / c->bright : 0.0);
            c->last_bright = c->bright;
            continue;
        }
        printf("  %s %s%s%.1f fps (dark %llu at %.1f stale %llu torn %llu remapped %llu idled %llu, sync %.2f ms copy %.2f ms)",
               c->slug, hands_parked ? "PARKED " : "", c->mapped ? "" : "learning ", (double)(c->bright - c->last_bright) / opt_status,
               (unsigned long long)c->dark, c->rc->dark_mean, (unsigned long long)c->stale,
               (unsigned long long)c->torn, (unsigned long long)c->repairs, (unsigned long long)c->idled,
               c->nsync ? c->sync_ns / 1e6 / c->nsync : 0.0, c->bright ? c->copy_ns / 1e6 / c->bright : 0.0);
        c->last_bright = c->bright;
    }

    printf("\n");
    fflush(stdout);
}

static void on_signal(int sig)
{
    (void)sig;
    stop = 1;
}

static void usage(const char *argv0)
{
    printf("Usage: %s [options]\n"
           "It needs its file capabilities (hands/run.sh install sets them) or sudo.\n"
           "  --sensor S     only cameras whose sensor name contains S (default: all mono cameras)\n"
           "  --dark R       a frame dimmer than R x the camera's recent brightest is dark (default 0.4)\n"
           "  --with-dark    also publish the dark frames, as extra ring cameras flagged FH_CAM_DARK\n"
           "  --with-color   also publish the Arcturus color cameras, flagged FH_CAM_COLOR, as NV12\n"
           "  --color-scale N  ... at 1/N of the sensor's size (2, the default: 1232x1232; or 4, 6...)\n"
           "  --color-fps F  ... at most F frames a second (default 30; they run at 60), as readers ask\n"
           "                 in /run/user/UID/frametop-hands/color-fps.view (ft-handview, when it draws\n"
           "                 a hand from them)\n"
           "  --color-idle F ... and F a second while no reader asks (default 0: none)\n"
           "  --status S     print a status line every S seconds, 0 for never (default 10)\n"
           "HANDS_VIEW_COLOR=0 in ~/.config/frametop.conf (or FT_...) turns --with-color\n"
           "off: then nothing would use them (hand tracking uses the mono cameras alone).\n"
           "Frames go to /run/user/UID/" FH_RING_NAME " (layout in fhring.h).\n", argv0);
}

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) {

        if (!strcmp(argv[i], "--sensor") && i + 1 < argc)
            opt_sensor = argv[++i];
        else if (!strcmp(argv[i], "--dark") && i + 1 < argc)
            opt_dark = atof(argv[++i]);
        else if (!strcmp(argv[i], "--with-dark"))
            opt_with_dark = true;
        else if (!strcmp(argv[i], "--with-color"))
            opt_with_color = true;
        else if (!strcmp(argv[i], "--color-scale") && i + 1 < argc && atoi(argv[i + 1]) >= 2 && atoi(argv[i + 1]) % 2 == 0)
            opt_color_scale = (unsigned)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--color-fps") && i + 1 < argc)
            opt_color_fps = atof(argv[++i]);
        else if (!strcmp(argv[i], "--color-idle") && i + 1 < argc)
            opt_color_idle = atof(argv[++i]);
        else if (!strcmp(argv[i], "--status") && i + 1 < argc)
            opt_status = atof(argv[++i]);
        else {
            usage(argv[0]);
            return strcmp(argv[i], "--help") ? 1 : 0;
        }
    }

    /* Nobody could ask for them: the camera hands are grey (HANDS_VIEW_COLOR=0, as
     * ft-handview reads it) */
    char view_setting[8];
    setting("HANDS_VIEW_COLOR", view_setting, sizeof(view_setting));
    late.allowed = opt_with_color;
    late.wanted_start = late.wanted_now = colorlate_wanted(view_setting);
    if (opt_with_color && !late.wanted_start) {
        printf("HANDS_VIEW_COLOR=0: no color cameras\n");
        opt_with_color = false;
    }
    color_fps = opt_color_idle < opt_color_fps ? opt_color_idle : opt_color_fps;

    bool root = geteuid() == 0;
    uid_t uid = getuid();
    gid_t gid = getgid();

    if (root)
        target_user(&uid, &gid);
    else if (!have_caps())
        die("no privileges to borrow XRService's buffers: run hands/run.sh install (it sets ft-camd's "
            "capabilities; a rebuild clears them), or start it with sudo");

    char err[512];

    /* Not the moment XRService appears: once it has opened every tracking camera (camstart.h). */
    if (!camstart_discover(&xr, "XRService", opt_sensor, err, sizeof(err)))
        die("%s", err);

    if (!tp_event_load(&ev_dqbuf, "v4l2", "v4l2_dqbuf", err, sizeof(err)))
        die("tracepoint v4l2:v4l2_dqbuf: %s", err);

    f_dq_minor = tp_field(&ev_dqbuf, "minor");
    f_dq_index = tp_field(&ev_dqbuf, "index");
    f_dq_ts    = tp_field(&ev_dqbuf, "timestamp");
    f_dq_seq   = tp_field(&ev_dqbuf, "sequence");

    if (f_dq_minor < 0 || f_dq_index < 0 || f_dq_ts < 0 || f_dq_seq < 0)
        die("v4l2_dqbuf lacks the minor/index/timestamp/sequence fields");

    int pidfd = (int)syscall(SYS_pidfd_open, xr.pid, 0u);

    if (pidfd < 0)
        die("pidfd_open(%d): %s", xr.pid, strerror(errno));

    printf("XRService pid %d\ncameras:\n", xr.pid);

    int nmono = 0;

    for (int i = 0; i < xr.ncameras && ncams < MAX_CAMS; i++) {

        xr_camera_t *cam = &xr.cameras[i];
        xr_layout_t lay;

        xr_camera_layout(cam, &lay);

        if (lay.fmt == XR_FMT_GREY8 && strstr(cam->sensor, opt_sensor))
            setup_camera(&cams[ncams++], cam, pidfd), nmono++;
        else if (lay.fmt == XR_FMT_NV12_WIDE) {
            late.xr_had_color = true;
            if (opt_with_color && setup_camera(&cams[ncams], cam, pidfd))
                ncams++, late.attached = true;
        }
    }

    if (!nmono)
        die("no mono camera matches '%s'", opt_sensor);

    /* XRService hasn't the colour cameras: another app may have taken them (Camera Control's own
     * colour Room View). Its buffers are borrowed the same way, read-only: nothing is taken from it. */
    int holder_pidfd = -1;
    if (opt_with_color && !late.xr_had_color && xr_color_holder(&holder, xr.pid)) {
        char comm[32] = "?", path[48];
        snprintf(path, sizeof(path), "/proc/%d/comm", holder.pid);
        FILE *f = fopen(path, "r");
        if (f) {
            if (fgets(comm, sizeof(comm), f))
                comm[strcspn(comm, "\n")] = 0;
            fclose(f);
        }
        late.other_had_color = true;
        holder_pidfd = (int)syscall(SYS_pidfd_open, holder.pid, 0u);
        if (holder_pidfd < 0)
            fprintf(stderr, "pidfd_open(%d, %s): %s: no colour cameras\n", holder.pid, comm, strerror(errno));
        else
            printf("%s pid %d has the colour cameras:\n", comm, holder.pid);
        for (int i = 0; holder_pidfd >= 0 && i < holder.ncameras && ncams < MAX_CAMS; i++) {
            xr_layout_t lay;
            xr_camera_layout(&holder.cameras[i], &lay);
            if (lay.fmt == XR_FMT_NV12_WIDE && setup_camera(&cams[ncams], &holder.cameras[i], holder_pidfd))
                cams[ncams++].other = true, late.attached = true;
        }
    }

    int cam_of[FH_RING_MAX_CAMS];
    bool dark_of[FH_RING_MAX_CAMS];
    int nring = ring_layout(cam_of, dark_of, FH_RING_MAX_CAMS);

    if (nring > FH_RING_MAX_CAMS)
        die("%d ring cameras (mono, color, dark twins) but the ring holds %d: drop --with-dark or --with-color, "
            "or pick cameras with --sensor", nring, FH_RING_MAX_CAMS);

    static tp_t tp;     /* large: pending-sample pool */
    tp_event_t *evs[1] = { &ev_dqbuf };

    if (!tp_open(&tp, evs, 1, err, sizeof(err)))
        die("%s", err);

    /* XRService closing a camera: let go of its buffers at once (xrclose.h) */
    static xrclose_t closes, holder_closes = { .fd = -1 };
    const char *nodes[MAX_CAMS], *held[MAX_CAMS];
    int nnodes = 0, nheld = 0;
    for (int i = 0; i < ncams; i++)
        if (cams[i].other)
            held[nheld++] = cams[i].cam->path;
        else
            nodes[nnodes++] = cams[i].cam->path;
    /* the app holding the colour cameras letting go of them (giving them back, or switching its
     * Room View): their buffers go at once too */
    if (nheld && xrclose_open(&holder_closes, holder.pid, held, nheld, NULL)) {
        struct epoll_event wake = { .events = EPOLLIN };
        epoll_ctl(tp.epfd, EPOLL_CTL_ADD, holder_closes.fd, &wake);
        if (holder_closes.n < nheld)
            fprintf(stderr, "inotify: watching %d of the holder's %d colour nodes (the others' letting go is caught "
                    "by its exit only)\n", holder_closes.n, nheld);
    } else if (nheld) {
        fprintf(stderr, "inotify: %s (the colour cameras' holder letting go is caught by its exit only)\n",
                strerror(errno));
    }
    if (xrclose_open(&closes, xr.pid, nodes, nnodes, NULL)) {
        for (int i = 0; i < ncams; i++)
            if (cams[i].color && !cams[i].other)  /* another app may keep them: wait for the mono ones only */
                xrclose_spare(&closes, cams[i].cam->path);
        struct epoll_event wake = { .events = EPOLLIN };
        epoll_ctl(tp.epfd, EPOLL_CTL_ADD, closes.fd, &wake);   /* wakes tp_poll, read below */
    } else {
        fprintf(stderr, "inotify: %s (XRService's camera restarts are caught by its exit only)\n", strerror(errno));
    }

    if (root)
        drop_root(uid, gid);
    else
        drop_caps();

    size_t ring_len;
    fh_ring_hdr_t *ring = (fh_ring_hdr_t *)ring_create(&ring_len);

    printf("ring %s (%.1f MB), running as uid %d without privileges\n", ring_file, ring_len / 1e6, (int)getuid());
    fflush(stdout);

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    uint64_t start = mono_ns(), last_status = start, last_want = 0, last_hands = 0, last_fmt = start;
    int rc = 0;
    bool xr_closed = false;

    while (!stop) {

        if (tp_poll(&tp, 100, on_sample, NULL) < 0) {
            rc = 1;
            break;
        }

        const char *let_go = holder_closes.fd >= 0 ? xrclose_check(&holder_closes) : NULL;
        if (let_go) {
            fprintf(stderr, "the app with the colour cameras closed %s: letting go of its buffers at once; "
                    "exiting so ft-camd starts on whoever has them next\n", let_go);
            rc = 4;
            xr_closed = true;   /* giving them back restarts XRService's cameras: wait that out too */
            break;
        }

        const char *closed = xrclose_check(&closes);
        if (closed) {
            fprintf(stderr, "XRService closed %s (restarting its cameras: colour module plugged in or unplugged, "
                    "or another app took the colour cameras): letting go of its buffers at once; exiting so "
                    "ft-camd starts on the cameras it opens next\n", closed);
            rc = 4;
            xr_closed = true;
            break;
        }

        uint64_t now = mono_ns();
        __atomic_store_n(&ring->heartbeat_ns, now, __ATOMIC_RELEASE);

        if (opt_with_color && now - last_want >= 200000000ull) {   /* often: a hand shown waits for its colour */
            color_want();
            last_want = now;
        }

        if (now - last_hands >= 200000000ull) {   /* a stat: often, so an unparked tracker gets frames soon */
            hands_want();
            last_hands = now;
        }

        const cam_t *silent = silent_camera(now);
        if (silent) {
            fprintf(stderr, "%s (video%d): no frames for %.1f s while the others run: XRService has moved "
                    "the cameras (colour module unplugged or plugged in?); exiting so ft-camd starts on the "
                    "new devices\n", silent->slug, silent->cam->node,
                    (double)(now - silent->last_event_ns) / 1e9);
            rc = 4;
            break;
        }

        if (now - last_fmt >= 1000000000ull) {
            last_fmt = now;
            const cam_t *moved = format_moved(now);
            if (moved) {
                fprintf(stderr, "%s (video%d): its node has another format now: XRService has moved the "
                        "cameras (colour module plugged in or unplugged?); exiting so ft-camd starts on the "
                        "new devices\n", moved->slug, moved->cam->node);
                rc = 4;
                break;
            }
            if (color_came()) {
                fprintf(stderr, "the colour cameras run now (XRService opened them after ft-camd started, or "
                        "HANDS_VIEW_COLOR was switched on): exiting so ft-camd starts with them\n");
                rc = 4;
                break;
            }
        }

        struct pollfd pf = { .fd = pidfd, .events = POLLIN };

        if (poll(&pf, 1, 0) > 0) {
            fprintf(stderr, "XRService exited\n");
            rc = 2;
            break;
        }

        struct pollfd hf = { .fd = holder_pidfd, .events = POLLIN };   /* (-1: ignored) */

        if (poll(&hf, 1, 0) > 0) {
            fprintf(stderr, "the app with the colour cameras exited: exiting so ft-camd starts on whoever "
                    "has them next\n");
            rc = 4;
            xr_closed = true;
            break;
        }

        if (opt_status > 0 && (double)(now - last_status) / 1e9 >= opt_status) {
            status((double)(now - start) / 1e9);
            last_status = now;
        }
    }

    release_buffers();          /* before anything else: XRService may be resetting its camera links */
    if (xr_closed) {            /* ...and stay off its cameras until it has the mono ones again (xrclose.h) */
        ring->heartbeat_ns = 0;
        static const char *how[] = { "XRService has its tracking cameras again; starting again", "XRService exited; starting again",
                                     "XRService hasn't its tracking cameras after 30 s; starting again",
                                     "stopped while waiting for XRService's cameras" };
        xrclose_settle_t s = xrclose_settle(&closes, 3000, 30000, 100, &stop);
        fprintf(stderr, "%s\n", how[s]);
        /* 5: XRService has held its cameras for 3 s, so start again at once. The service does that
         * itself (frametop-camd.service's ExecStopPost) rather than through Restart=, whose delay
         * grows to 5 s and resets only when SteamVR starts it: with Room View switched a few times
         * every switch waited the whole 5 s. Each such exit waited 3 s first, so it can't loop fast. */
        if (s == XRCLOSE_SETTLED)
            rc = 5;
    }
    xrclose_close(&closes);
    if (holder_closes.fd >= 0)
        xrclose_close(&holder_closes);
    tp_close(&tp);
    ring->heartbeat_ns = 0;     /* tells readers the writer is gone */

    return rc;
}
