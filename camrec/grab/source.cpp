#include "source.h"

extern "C" {
#include "../../hands/camd/tp.h"
#include "../../hands/camd/xrcams.h"
}

#include <cerrno>
#include <cstring>
#include <linux/dma-buf.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <utility>
#include <unistd.h>

#ifndef SYS_pidfd_open
#define SYS_pidfd_open 434
#endif
#ifndef SYS_pidfd_getfd
#define SYS_pidfd_getfd 438
#endif

namespace camgrab {
namespace {

constexpr int kMaxIndex = 32;

struct Camera {
    unsigned minor = 0;
    int count = 0;
    int fd[kMaxIndex];
    const uint8_t *map[kMaxIndex];
};

// Make the CPU's view of a buffer the camera wrote current (and say when the read is over).
void Sync(int fd, uint64_t flags) {
    dma_buf_sync s = {flags | DMA_BUF_SYNC_READ};
    ioctl(fd, DMA_BUF_IOCTL_SYNC, &s);
}

bool IsColour(const xr_camera_t &c) { return c.pixfmt == V4L2_PIX_FMT_NV12 && strstr(c.sensor, "imx616"); }

}  // namespace

struct Source::State {
    xr_state_t xr;
    tp_t tp;
    tp_event_t dqbuf;
    int fMinor = -1, fIndex = -1, fSeq = -1;
    int pidfd = -1;
    bool tracing = false;
    Camera cams[2];
    const OnPicture *on = nullptr;

    static void Sample(void *ctx, const tp_sample_t *s) {
        State &st = *static_cast<State *>(ctx);
        const int64_t minor = tp_get(s->ev, st.fMinor, s->raw, s->rawlen);
        const int64_t index = tp_get(s->ev, st.fIndex, s->raw, s->rawlen);
        for (int eye = 0; eye < 2; ++eye) {
            const Camera &cam = st.cams[eye];
            if (int64_t(cam.minor) != minor || index < 0 || index >= cam.count) continue;
            Picture p;
            p.eye = eye;
            p.index = int(index);
            p.seq = uint32_t(tp_get(s->ev, st.fSeq, s->raw, s->rawlen));
            p.timeNs = s->time;
            p.data = cam.map[index];
            Sync(cam.fd[index], DMA_BUF_SYNC_START);
            (*st.on)(p);
            Sync(cam.fd[index], DMA_BUF_SYNC_END);
        }
    }
};

Source::Source() : s_(new State()) {}

Source::~Source() {
    if (s_->tracing) tp_close(&s_->tp);
    if (s_->pidfd >= 0) close(s_->pidfd);
}

bool Source::Open(std::string &err) {
    State &st = *s_;
    char why[512] = "";
    if (!xr_discover(&st.xr, "XRService", why, sizeof(why))) return err = why, false;

    // The left camera is the module's sensor at 0-001a (XRService's log names them); without
    // that name, the one on the lower node.
    const xr_camera_t *found[2] = {nullptr, nullptr};
    for (int i = 0; i < st.xr.ncameras; ++i) {
        const xr_camera_t &c = st.xr.cameras[i];
        if (!IsColour(c)) continue;
        if (!found[0]) found[0] = &c;
        else if (!found[1]) found[1] = &c;
    }
    if (!found[0] || !found[1])
        return err = "SteamVR isn't running the colour cameras: they run while the headset is worn "
                     "and Room View is in colour",
               false;
    if (strstr(found[1]->sensor, "001a") || (!strstr(found[0]->sensor, "001a") && found[1]->node < found[0]->node))
        std::swap(found[0], found[1]);

    xr_layout_t lay;
    xr_camera_layout(found[0], &lay);
    width_ = int(found[0]->width);
    height_ = int(lay.height);
    pitch_ = int(lay.pitch);
    const size_t need = size_t(pitch_) * size_t(height_ + height_ / 2);

    st.pidfd = int(syscall(SYS_pidfd_open, st.xr.pid, 0u));
    if (st.pidfd < 0) return err = std::string("pidfd_open: ") + strerror(errno), false;

    for (int eye = 0; eye < 2; ++eye) {
        const xr_camera_t &c = *found[eye];
        Camera &cam = st.cams[eye];
        if (c.width != found[0]->width || c.height != found[0]->height || c.planesize[0] < need || width_ > pitch_)
            return err = std::string(c.path) + ": not the picture layout ft-camgrab knows", false;
        if (c.nqbuf <= 0 || c.nqbuf > kMaxIndex)
            return err = std::string(c.path) + ": VIDIOC_QUERYBUF doesn't say which buffers are its own", false;
        cam.minor = c.minor;
        for (int i = 0; i < c.nqbuf; ++i) {
            cam.fd[i] = int(syscall(SYS_pidfd_getfd, st.pidfd, c.qbuf_xfd[i], 0u));
            if (cam.fd[i] < 0) return err = std::string("pidfd_getfd: ") + strerror(errno), false;
            void *m = mmap(nullptr, c.planesize[0], PROT_READ, MAP_SHARED, cam.fd[i], 0);
            if (m == MAP_FAILED) return err = std::string("mmap: ") + strerror(errno), false;
            cam.map[i] = static_cast<const uint8_t *>(m);
        }
        cam.count = c.nqbuf;
    }

    if (!tp_event_load(&st.dqbuf, "v4l2", "v4l2_dqbuf", why, sizeof(why)))
        return err = std::string("tracepoint v4l2:v4l2_dqbuf: ") + why, false;
    st.fMinor = tp_field(&st.dqbuf, "minor");
    st.fIndex = tp_field(&st.dqbuf, "index");
    st.fSeq = tp_field(&st.dqbuf, "sequence");
    if (st.fMinor < 0 || st.fIndex < 0 || st.fSeq < 0) return err = "v4l2_dqbuf lacks the minor, index or sequence field", false;
    tp_event_t *events[1] = {&st.dqbuf};
    if (!tp_open(&st.tp, events, 1, why, sizeof(why))) return err = why, false;
    st.tracing = true;
    return true;
}

bool Source::Poll(int timeoutMs, const OnPicture &on) {
    State &st = *s_;
    st.on = &on;
    if (tp_poll(&st.tp, timeoutMs, &State::Sample, &st) < 0) return false;
    pollfd pf = {st.pidfd, POLLIN, 0};
    return poll(&pf, 1, 0) <= 0;   // readable: XRService has exited
}

uint64_t Source::lost() const { return s_->tp.lost; }

}  // namespace camgrab
