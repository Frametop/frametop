// enctest - can the Frame's encoder take both eyes of the colour module at full size and rate?
// A lab tool: it opens two HEVC sessions (together/media/irisenc.h), copies a moving test
// picture into each at --fps for --seconds, and says how many pictures each took and gave back.
// The streams go to DIR/left.hevc and DIR/right.hevc.
//
//   enctest DIR [--width 2560] [--height 2464] [--fps 60] [--seconds 5] [--mbit 50]
//
// Build: camrec/lab/build.sh. Run it with nobody in the headset the first time a size is tried:
// the encoder has reset the Frame over a width it didn't like (irisenc.h, kWidthStep).
#include "../../together/media/irisenc.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <poll.h>
#include <string>
#include <time.h>
#include <vector>

namespace {

int64_t NowUs() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return int64_t(ts.tv_sec) * 1000000 + ts.tv_nsec / 1000;
}

// NV12 test pictures: a diagonal gradient with noise, shifted a little in each.
std::vector<std::vector<uint8_t>> Pictures(int stride, int width, int height, size_t chroma, size_t size) {
    std::vector<std::vector<uint8_t>> out(4, std::vector<uint8_t>(size, 128));
    uint32_t seed = 12345;
    for (int n = 0; n < 4; ++n)
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x) {
                seed = seed * 1664525u + 1013904223u;
                out[n][size_t(y) * stride + x] = uint8_t(((x + y + n * 16) >> 3) + ((seed >> 24) & 7));
            }
    (void)chroma;
    return out;
}

struct Eye {
    irisenc::Encoder enc;
    FILE *file = nullptr;
    int queued = 0, units = 0, full = 0, keys = 0;
    size_t bytes = 0;
    double copyMs = 0;

    void Drain() {
        irisenc::Unit u;
        while (enc.Dequeue(u)) {
            fwrite(u.data, 1, u.size, file);
            ++units;
            keys += u.key;
            bytes += u.size;
        }
    }
};

}  // namespace

int main(int argc, char **argv) {
    if (argc < 2) return fprintf(stderr, "usage: enctest DIR [--width W] [--height H] [--fps F] [--seconds S] [--mbit M]\n"), 2;
    const std::string dir = argv[1];
    int width = 2560, height = 2464, fps = 60, mbit = 50;
    double seconds = 5;
    for (int i = 2; i + 1 < argc; i += 2) {
        const std::string a = argv[i];
        if (a == "--width") width = atoi(argv[i + 1]);
        else if (a == "--height") height = atoi(argv[i + 1]);
        else if (a == "--fps") fps = atoi(argv[i + 1]);
        else if (a == "--seconds") seconds = atof(argv[i + 1]);
        else if (a == "--mbit") mbit = atoi(argv[i + 1]);
    }

    Eye eyes[2];
    const char *names[2] = {"left", "right"};
    for (int e = 0; e < 2; ++e) {
        irisenc::Config cfg;
        cfg.width = width;
        cfg.height = height;
        cfg.fps = fps;
        cfg.bitrate = mbit * 1000000;
        cfg.keyframeEvery = fps;
        std::string err;
        if (!eyes[e].enc.Open(cfg, err)) return fprintf(stderr, "%s: %s\n", names[e], err.c_str()), 1;
        eyes[e].file = fopen((dir + "/" + names[e] + ".hevc").c_str(), "wb");
        if (!eyes[e].file) return perror("output"), 1;
    }
    irisenc::Encoder &first = eyes[0].enc;
    if (first.format() != irisenc::Format::kNv12) return fprintf(stderr, "the encoder takes no NV12 here\n"), 1;
    printf("%dx%d at %d fps, %d Mbit/s an eye: rows of %d bytes, %zu bytes a picture\n", width, height, fps, mbit, first.stride(),
           first.frameSize());
    const auto pictures = Pictures(first.stride(), width, height, first.chroma(), first.frameSize());

    const int64_t start = NowUs(), period = 1000000 / fps;
    const int total = int(seconds * fps);
    for (int n = 0; n < total; ++n) {
        const int64_t due = start + n * period;
        for (int64_t now = NowUs(); now < due; now = NowUs()) {
            pollfd fds[2] = {{eyes[0].enc.fd(), POLLIN, 0}, {eyes[1].enc.fd(), POLLIN, 0}};
            poll(fds, 2, int((due - now) / 1000));
            for (Eye &eye : eyes) eye.Drain();
        }
        for (Eye &eye : eyes) {
            int slot = -1;
            uint8_t *p = eye.enc.Map(slot);
            if (!p) {
                ++eye.full;
                continue;
            }
            const int64_t t0 = NowUs();
            memcpy(p, pictures[n % 4].data(), eye.enc.frameSize());
            eye.copyMs += (NowUs() - t0) / 1000.0;
            if (eye.enc.Queue(slot, n * period)) ++eye.queued;
            eye.Drain();
        }
    }
    for (const int64_t until = NowUs() + 500000; NowUs() < until;) {
        pollfd fds[2] = {{eyes[0].enc.fd(), POLLIN, 0}, {eyes[1].enc.fd(), POLLIN, 0}};
        poll(fds, 2, 50);
        for (Eye &eye : eyes) eye.Drain();
    }
    for (int e = 0; e < 2; ++e) {
        Eye &eye = eyes[e];
        printf("%-5s %d of %d pictures queued (%d found the encoder full), %d encoded with %d keyframes, %.1f Mbit/s, copy %.2f ms\n",
               names[e], eye.queued, total, eye.full, eye.units, eye.keys, eye.bytes * 8 / seconds / 1e6,
               eye.queued ? eye.copyMs / eye.queued : 0.0);
        fclose(eye.file);
    }
    return 0;
}
