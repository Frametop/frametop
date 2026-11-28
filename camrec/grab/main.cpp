// ft-camgrab - record the Arcturus colour cameras from the stream SteamVR already runs, both
// eyes at the module's full size and rate, without the camera app.
//
//   ft-camgrab DIR [--mbit 50]
//
// It borrows SteamVR's camera buffers (source.h), then gives up its privileges (privs.h) and
// copies each eye's pictures into the Frame's encoder (eye.h) until SIGINT or SIGTERM. In DIR:
//   left.hevc, right.hevc   the two eyes, a picture for every 1/60 s from the same moment
//   started                 written once whole pictures are being recorded: when the first was
//                           taken, and the sizes
//   finished                written at the end: how many pictures, and why it ended
// ft-camrec starts it, records the sound beside it and muxes the three (camrec/README.md).
//
// Exit: 0 stopped by a signal, 1 couldn't set up, 2 the pictures stopped coming (headset off,
// Room View out of colour, SteamVR gone; what was recorded is kept), 3 no pictures came at all,
// 5 the cameras run at half size (camrec/camsize.py).
//
// Build: camrec/build.sh (it runs on the host: linked statically).
#include "eye.h"
#include "privs.h"
#include "source.h"
#include "whole.h"

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <time.h>
#include <unistd.h>

namespace {

using camgrab::Eye;
using camgrab::Picture;
using camgrab::Whole;

constexpr int kFps = 60;                         // the rate SteamVR runs the colour cameras at
constexpr uint64_t kPairNs = 8000000;            // both eyes' pictures of one moment come this close
constexpr uint64_t kFirstNs = 5000000000ull;     // no pictures by then: none are coming
constexpr uint64_t kSilentNs = 3000000000ull;    // none for this long while recording: they've stopped
constexpr uint64_t kStatusNs = 10000000000ull;
const char *const kNames[2] = {"left", "right"};

volatile sig_atomic_t g_stop = 0;
void OnSignal(int) { g_stop = 1; }

uint64_t Now(clockid_t clock) {
    timespec ts;
    clock_gettime(clock, &ts);
    return uint64_t(ts.tv_sec) * 1000000000ull + uint64_t(ts.tv_nsec);
}

// DIR/NAME with `text`, whole or not at all.
bool WriteFile(const std::string &dir, const char *name, const std::string &text) {
    const std::string path = dir + "/" + name, tmp = path + ".tmp";
    FILE *f = fopen(tmp.c_str(), "w");
    if (!f) return false;
    const bool ok = fputs(text.c_str(), f) >= 0;
    return (fclose(f) == 0) && ok && rename(tmp.c_str(), path.c_str()) == 0;
}

struct Recording {
    std::string dir;
    camgrab::Source source;
    Eye eyes[2];
    Whole whole;
    Whole::Answer answer = Whole::Answer::kUnknown;
    bool have[2] = {false, false};
    uint32_t lastSeq[2] = {0, 0};
    uint64_t lastNs[2] = {0, 0};
    uint64_t pictureNs = 0;   // when the last picture came
    uint64_t firstNs = 0;     // the first recorded picture's time, 0 before it
    uint64_t firstRealNs = 0; // ... on the wall clock, for lining the sound up
    bool announced = false;

    void On(const Picture &p) {
        pictureNs = p.timeNs;
        answer = whole.Look(p.eye, p.index, p.data);
        if (answer == Whole::Answer::kNo) return;
        if (!eyes[0].begun()) {
            // Start both eyes on the same moment: the pictures after the first pair seen.
            const int other = 1 - p.eye;
            have[p.eye] = true;
            lastSeq[p.eye] = p.seq;
            lastNs[p.eye] = p.timeNs;
            if (have[other] && p.timeNs - lastNs[other] < kPairNs)
                for (int e = 0; e < 2; ++e) eyes[e].Begin(lastSeq[e] + 1);
            return;
        }
        if (!firstNs) {
            firstNs = p.timeNs;
            firstRealNs = Now(CLOCK_REALTIME) - (Now(CLOCK_MONOTONIC) - p.timeNs);
        }
        eyes[p.eye].Take(p.seq, p.data);
    }

    // DIR/started, once pictures are being recorded and are known to be whole ones.
    void Announce() {
        if (announced || !firstNs || answer != Whole::Answer::kYes) return;
        char text[256];
        snprintf(text, sizeof(text), "start_realtime_ns=%llu\nwidth=%d\nheight=%d\nencoded_width=%d\nfps=%d\n",
                 static_cast<unsigned long long>(firstRealNs), source.width(), source.height(), eyes[0].encodedWidth(), kFps);
        announced = WriteFile(dir, "started", text);
    }

    void Status(double seconds) const {
        fprintf(stderr, "[%.0f s]", seconds);
        for (int e = 0; e < 2; ++e) {
            const Eye::Counts &c = eyes[e].counts();
            fprintf(stderr, "  %s %ld pictures (%ld repeated, %ld given up, encoder full %ld times, copy %.2f ms, %.1f Mbit/s)",
                    kNames[e], c.written, c.repeats, c.dropped, c.full, c.queued ? c.copyMs / c.queued : 0.0,
                    seconds > 0 ? c.bytes * 8 / seconds / 1e6 : 0.0);
        }
        fprintf(stderr, "  %llu samples lost\n", static_cast<unsigned long long>(source.lost()));
    }
};

int Usage() {
    fprintf(stderr, "usage: ft-camgrab DIR [--mbit N]   (ft-camrec runs it: camrec/README.md)\n");
    return 1;
}

}  // namespace

int main(int argc, char **argv) {
    if (argc < 2 || argv[1][0] == '-') return Usage();
    int mbit = 50;
    for (int i = 2; i < argc; i += 2) {
        if (i + 1 >= argc || strcmp(argv[i], "--mbit") != 0) return Usage();
        mbit = atoi(argv[i + 1]);
    }
    if (mbit < 1 || mbit > 200) return fprintf(stderr, "--mbit: 1 to 200\n"), 1;

    static Recording rec;
    rec.dir = argv[1];
    char why[512] = "";
    std::string err;
    if (!privs_ready(why, sizeof(why))) return fprintf(stderr, "ft-camgrab: %s\n", why), 1;
    if (!rec.source.Open(err)) return fprintf(stderr, "ft-camgrab: %s\n", err.c_str()), 1;
    if (!privs_drop(why, sizeof(why))) return fprintf(stderr, "ft-camgrab: %s\n", why), 1;

    Eye::Size size;
    size.width = rec.source.width();
    size.height = rec.source.height();
    size.pitch = rec.source.pitch();
    rec.whole.Size(size.width, size.height, size.pitch);
    for (int e = 0; e < 2; ++e)
        if (!rec.eyes[e].Open(rec.dir + "/" + kNames[e] + ".hevc", size, kFps, mbit * 1000000, err))
            return fprintf(stderr, "ft-camgrab: %s eye: %s\n", kNames[e], err.c_str()), 1;
    fprintf(stderr, "ft-camgrab: both eyes at %dx%d, %d a second, %d Mbit/s each, as uid %d without privileges\n", size.width,
            size.height, kFps, mbit, int(getuid()));

    signal(SIGINT, OnSignal);
    signal(SIGTERM, OnSignal);
    const camgrab::Source::OnPicture on = [](const Picture &p) { rec.On(p); };
    const uint64_t began = Now(CLOCK_MONOTONIC);
    uint64_t lastStatus = began;
    const char *reason = "signal";
    int code = 0;
    while (!g_stop) {
        if (!rec.source.Poll(4, on)) {
            reason = "SteamVR's camera service stopped";
            code = 2;
            break;
        }
        for (Eye &eye : rec.eyes) eye.Drain();
        rec.Announce();
        const uint64_t now = Now(CLOCK_MONOTONIC);
        if (rec.answer == Whole::Answer::kNo) {
            reason = "the cameras run at half size";
            code = 5;
            break;
        }
        if (!rec.firstNs && now - began > kFirstNs) {
            reason = "no pictures came";
            code = 3;
            break;
        }
        if (rec.firstNs && now - rec.pictureNs > kSilentNs) {
            reason = "the pictures stopped coming";
            code = 2;
            break;
        }
        if (now - lastStatus >= kStatusNs) {
            rec.Status(rec.firstNs ? (now - rec.firstNs) / 1e9 : 0.0);
            lastStatus = now;
        }
    }

    for (Eye &eye : rec.eyes) eye.Finish(500);
    const double seconds = rec.firstNs ? (Now(CLOCK_MONOTONIC) - rec.firstNs) / 1e9 : 0.0;
    rec.Status(seconds);
    char text[512];
    snprintf(text, sizeof(text), "reason=%s\nleft_pictures=%ld\nright_pictures=%ld\nrepeated=%ld\ngiven_up=%ld\nsamples_lost=%llu\n", reason,
             rec.eyes[0].counts().written, rec.eyes[1].counts().written, rec.eyes[0].counts().repeats + rec.eyes[1].counts().repeats,
             rec.eyes[0].counts().dropped + rec.eyes[1].counts().dropped, static_cast<unsigned long long>(rec.source.lost()));
    WriteFile(rec.dir, "finished", text);
    if (code) fprintf(stderr, "ft-camgrab: %s\n", reason);
    return code;
}
