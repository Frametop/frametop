/*
 * xrcams - find the headset cameras and the DMA-BUF queues XRService feeds them.
 *
 * Adapted from framecap.c in FrameEyeCameraFeed (vendor/FrameEyeCameraFeed),
 * MIT License, Copyright (c) 2026 Curtis English. See LICENSE.FrameEyeCameraFeed.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/types.h>

#include <linux/videodev2.h>

#define XR_MAX_CAMERAS  16
#define XR_MAX_GROUPS   32
#define XR_MAX_RUNBUFS 128
#define XR_SENSOR_LEN   64

typedef struct {
    int         node;                   /* N from /dev/videoN                */
    unsigned    minor;                  /* char device minor, as tracepoints report it */
    char        path[64];
    unsigned    width;
    unsigned    height;
    unsigned    bytesperline;
    unsigned    nplanes;
    size_t      planesize[VIDEO_MAX_PLANES];
    uint32_t    pixfmt;
    char        sensor[XR_SENSOR_LEN];  /* media entity name of the sensor   */
    const char *role;
    bool        mplane;                 /* a multi-planar queue (for asking VIDIOC_QUERYBUF again) */
    int         nqbuf;                  /* V4L2 indices VIDIOC_QUERYBUF named */
    int         qbuf_xfd[XR_MAX_RUNBUFS]; /* index -> its plane 0 fd in XRService */
    size_t      qbuf_size[XR_MAX_RUNBUFS]; /* that fd's DMA-BUF size; 0: not a DMA-BUF there */
} xr_camera_t;

typedef struct {
    int    xfd;                         /* plane 0 descriptor in XRService   */
    int    xfd1;                        /* plane 1 descriptor in XRService   */
    size_t size;
    size_t size1;
} xr_bufref_t;

/* One run of buffers XRService allocated for a camera queue, in allocation order. */
typedef struct {
    size_t       planesize[2];
    int          nbufs;
    xr_bufref_t  buf[XR_MAX_RUNBUFS];
    char         sensor[XR_SENSOR_LEN]; /* from the preceding sensor subdev  */
    xr_camera_t *cam;
    bool         exact;                 /* cam is from VIDIOC_QUERYBUF, not the order */
} xr_group_t;

typedef struct {
    pid_t       pid;
    xr_camera_t cameras[XR_MAX_CAMERAS];
    int         ncameras;
    xr_group_t  groups[XR_MAX_GROUPS];
    int         ngroups;
} xr_state_t;

typedef enum {
    XR_FMT_GREY8,       /* 8-bit mono                                           */
    XR_FMT_NV12,        /* 8-bit Y plane then interleaved UV, same pitch        */
    XR_FMT_NV12_WIDE    /* NV12 in rows much wider than the picture: the Arcturus */
                        /* colour cameras (colorpic.h)                            */
} xr_fmt_t;

/* Where the image really sits in plane 0; V4L2's numbers can be misleading. */
typedef struct {
    xr_fmt_t fmt;
    unsigned pitch;     /* bytes per row                                        */
    unsigned rows;      /* rows in plane 0: luma, plus chroma for YUV           */
    unsigned width;     /* valid pixels per row                                 */
    unsigned height;    /* luma rows                                            */
} xr_layout_t;

/* Scan XRService's descriptors and the media graph. Needs root. */
bool     xr_discover(xr_state_t *st, const char *process, char *err, size_t errn);
/* The same for a process already known. */
bool     xr_discover_pid(xr_state_t *st, pid_t pid, char *err, size_t errn);
/*
 * Another process than skip (and this one) streaming the Arcturus colour cameras into buffers
 * VIDIOC_QUERYBUF names: Arcturus Vision Camera's Camera Control, which takes them from XRService
 * for its own colour Room View. Its pid, with st discovered as xr_discover would; 0 (st cleared)
 * if none. Works without privileges for a process of the same user (its /proc fd table and the
 * camera nodes are the user's to read); borrowing its buffers needs them (pidfd_getfd).
 */
pid_t    xr_color_holder(xr_state_t *st, pid_t skip);
/*
 * Whether a discovered process's camera is an Arcturus colour camera ft-camd could borrow from it:
 * one of the module's sensors (XR_FMT_NV12_WIDE), every buffer VIDIOC_QUERYBUF names a different
 * DMA-BUF in that process's own fd table, each holding the picture. Any handle can query a queue,
 * so a process that only has the node open names buffers it doesn't hold. The one test for both
 * xr_color_holder and a colour camera that starts streaming later (camd.c).
 */
bool     xr_color_borrowable(const xr_camera_t *cam);
unsigned xr_camera_stride(const xr_camera_t *c);
/*
 * A camera's own queues are the ones bound to it whose planes hold `need` bytes of image.
 * Whether it has one, and (exact, when not NULL) whether VIDIOC_QUERYBUF bound one.
 */
bool     xr_camera_owns(const xr_state_t *st, const xr_camera_t *cam, size_t need, bool *exact);
/*
 * Whether to look for the camera's frames in this queue: its own queues when it has any. The
 * two upper cameras share one 32-buffer run, bound to only one of them, so a camera without
 * its own gets every queue that fits and belongs to a camera of the same model.
 */
bool     xr_group_serves(const xr_state_t *st, const xr_group_t *g, const xr_camera_t *cam, size_t need);
/*
 * Whether VIDIOC_QUERYBUF named all of a camera's buffers well enough to map each index straight to
 * its buffer: at least one index, each a different DMA-BUF in XRService's fd table holding at
 * least need bytes.
 */
bool     xr_camera_queried(const xr_camera_t *cam, size_t need);
/* Whether VIDIOC_QUERYBUF on fd, the camera's node, still names the buffers discovery saw. */
bool     xr_camera_requery(int fd, const xr_camera_t *cam);
void     xr_camera_layout(const xr_camera_t *c, xr_layout_t *l);
const char *xr_fmt_name(xr_fmt_t f);
void     xr_print(const xr_state_t *st, FILE *f);
void     xr_slugify(const char *in, char *out, size_t n);
