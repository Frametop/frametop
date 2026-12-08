/*
 * hands/camd/xrcams.c's camera maps, offline: which role a sensor's name gives
 * (role_for_sensor), where the image really sits in plane 0 (xr_camera_stride,
 * xr_camera_layout) for the cameras measured on the Frame, xr_slugify, and when the buffers
 * VIDIOC_QUERYBUF names can be mapped as named (size_qbufs, xr_camera_queried). Pinned as they
 * behave now; no device, no XRService, nothing opened. xrcams.c is included to reach its
 * static role_for_sensor.
 *
 *   gcc -std=gnu11 -Wall -Wextra -Werror hands/tests/xrcams_test.c -o build/tests/xrcams-test
 */
#include "../camd/xrcams.c"

static int failures;

#define CHECK(cond, ...) do { if (!(cond)) { failures++; fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
    fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

static xr_camera_t cam(unsigned w, unsigned h, uint32_t fmt, unsigned bpl, size_t plane0,
                       const char *sensor, const char *role)
{
    xr_camera_t c;
    memset(&c, 0, sizeof c);
    c.width = w, c.height = h, c.pixfmt = fmt, c.bytesperline = bpl, c.planesize[0] = plane0;
    snprintf(c.sensor, sizeof c.sensor, "%s", sensor);
    c.role = role;
    return c;
}

/* XRService's fd table as scan_xr_fds leaves it: one DMA-BUF of size bytes at each of xfds */
static void fake_fds(const int *xfds, int n, size_t size)
{
    nfdents = 0;
    for (int i = 0; i < n; i++)
        fdents[nfdents++] = (fdent_t){ .xfd = xfds[i], .kind = FD_DMABUF, .size = size };
}

static void check_layout(const char *what, const xr_camera_t *c, xr_fmt_t fmt, unsigned pitch,
                         unsigned rows, unsigned width)
{
    xr_layout_t l;
    xr_camera_layout(c, &l);
    CHECK(l.fmt == fmt && l.pitch == pitch && l.rows == rows && l.width == width && l.height == c->height,
          "%s: got %s pitch %u rows %u width %u height %u", what, xr_fmt_name(l.fmt), l.pitch, l.rows,
          l.width, l.height);
}

int main(void)
{
    /* sensor -> role */
    CHECK(!strcmp(role_for_sensor("og01a1b 2-0060"), "tracking"), "side fisheye");
    CHECK(!strcmp(role_for_sensor("og0ve10 3-0010"), "tracking"), "upper");
    CHECK(!strcmp(role_for_sensor("arcimx616 5-001a"), "passthrough"), "Arcturus colour");
    CHECK(!strcmp(role_for_sensor("ov7251 eye"), "unknown"), "anything else");

    /* the side cameras through the ISP: NV12, 1056 wide, 1152 bytes a row; the luma is the image */
    xr_camera_t side = cam(1056, 1024, V4L2_PIX_FMT_NV12, 1056, (size_t)1152 * 1024 * 3 / 2, "og01a1b", "tracking");
    CHECK(xr_camera_stride(&side) == 1152, "side stride %u", xr_camera_stride(&side));
    check_layout("side, ISP", &side, XR_FMT_GREY8, 1152, 1024, 1056);
    /* ...with a plane 0 that holds the luma alone */
    side.planesize[0] = (size_t)1152 * 1024;
    CHECK(xr_camera_stride(&side) == 1152, "luma-only stride %u", xr_camera_stride(&side));

    /* the side cameras without the ISP: grey, rows as V4L2 says */
    xr_camera_t grey = cam(640, 480, V4L2_PIX_FMT_GREY, 640, 0, "og0ve10", "tracking");
    CHECK(xr_camera_stride(&grey) == 640, "grey stride %u", xr_camera_stride(&grey));
    check_layout("upper, grey", &grey, XR_FMT_GREY8, 640, 480, 640);
    grey.bytesperline = 0;
    CHECK(xr_camera_stride(&grey) == 640, "no bytesperline: the width");
    /* a plane 0 size that makes no sense: back to bytesperline */
    grey = cam(640, 480, V4L2_PIX_FMT_GREY, 704, 100, "og0ve10", "tracking");
    CHECK(xr_camera_stride(&grey) == 704, "nonsense plane size: stride %u", xr_camera_stride(&grey));

    /* the Arcturus colour camera: 10-bit packed YUV 4:2:0, 3080 bytes padded to 3328, 1972 valid */
    xr_camera_t colour = cam(2464, 2464, V4L2_PIX_FMT_NV12, 2464, (size_t)3328 * 3696, "arcimx616", "passthrough");
    check_layout("Arcturus", &colour, XR_FMT_YUV420_10P, 3328, 3696, 1972);

    /* NV12 that isn't a tracking camera: luma and chroma */
    xr_camera_t nv12 = cam(1280, 720, V4L2_PIX_FMT_NV12, 1280, (size_t)1280 * 720 * 3 / 2, "other", "unknown");
    check_layout("NV12", &nv12, XR_FMT_NV12, 1280, 1080, 1280);

    CHECK(!strcmp(xr_fmt_name(XR_FMT_GREY8), "grey8") && !strcmp(xr_fmt_name(XR_FMT_NV12), "nv12") &&
          !strcmp(xr_fmt_name(XR_FMT_YUV420_10P), "yuv420_10p") && !strcmp(xr_fmt_name((xr_fmt_t)99), "?"),
          "format names");

    /* the side camera as measured 2026-12-07: sixteen indices, each its own DMA-BUF */
    static xr_state_t st;
    int xfds[16];
    for (int k = 0; k < 16; k++)
        xfds[k] = 233 + 2 * k;
    fake_fds(xfds, 16, 1769472);
    st.ncameras = 1;
    st.cameras[0].nqbuf = 16;
    memcpy(st.cameras[0].qbuf_xfd, xfds, sizeof xfds);
    size_qbufs(&st);
    const xr_camera_t *qc = &st.cameras[0];
    CHECK(qc->qbuf_size[0] == 1769472 && qc->qbuf_size[15] == 1769472, "sizes from the fd table");
    CHECK(xr_camera_queried(qc, (size_t)1056 * 1024), "all sixteen named and big enough: mapped as named");
    CHECK(xr_camera_queried(qc, 1769472), "exactly big enough");
    CHECK(!xr_camera_queried(qc, 1769473), "too small for the image: learned instead");

    /* one index's descriptor isn't a DMA-BUF in XRService's table (closed, or reused) */
    fdents[5].kind = FD_VIDEO;
    size_qbufs(&st);
    CHECK(qc->qbuf_size[5] == 0 && !xr_camera_queried(qc, 1024), "a named fd that isn't a DMA-BUF");
    /* ...or isn't in the table at all */
    fake_fds(xfds, 15, 1769472);
    size_qbufs(&st);
    CHECK(qc->qbuf_size[15] == 0 && !xr_camera_queried(qc, 1024), "a named fd that's gone");

    /* two indices naming one buffer can't both be right */
    fake_fds(xfds, 16, 1769472);
    st.cameras[0].qbuf_xfd[7] = xfds[3];
    size_qbufs(&st);
    CHECK(!xr_camera_queried(qc, 1024), "one buffer at two indices");
    st.cameras[0].qbuf_xfd[7] = xfds[7];

    /* nothing named (QUERYBUF failed, or XRService hasn't queued yet) */
    st.cameras[0].nqbuf = 0;
    CHECK(!xr_camera_queried(qc, 1024), "nothing named");

    /* no device to ask: the buffers count as changed, so ft-camd looks again */
    st.cameras[0].nqbuf = 16;
    CHECK(!xr_camera_requery(-1, qc), "a failed VIDIOC_QUERYBUF names other buffers");

    char out[8];
    xr_slugify("og01a1b 2/0060", out, sizeof out);
    CHECK(!strcmp(out, "og01a1b"), "slug cut to the buffer: %s", out);
    char big[32];
    xr_slugify("og01a1b 2/0060", big, sizeof big);
    CHECK(!strcmp(big, "og01a1b_2_0060"), "slug: %s", big);

    printf("xrcams_test: %s (%d failures)\n", failures ? "FAILED" : "ok", failures);
    return failures != 0;
}
