// One eye's recording: the camera's pictures into the Frame's encoder, and what comes out into
// a file (an HEVC elementary stream; ft-camrec muxes the two eyes and the sound afterwards).
//
// The file holds one picture for every 1/fps from the first on, whatever happened: the muxer
// gives them times by counting, so a picture short would put the eye ahead of the other and of
// the sound. When the camera skipped a picture, or the encoder had no room for one, the next
// picture is taken once more to fill its place.
//
// The encoder takes widths in steps of 128 (together/media/irisenc.h), so a picture is padded on
// the right to encodedWidth(); the muxer crops that off again.
#pragma once

#include "../../together/media/irisenc.h"

#include <cstdint>
#include <cstdio>
#include <string>

namespace camgrab {

class Eye {
  public:
    struct Size {
        int width = 0, height = 0;   // the picture
        int pitch = 0;               // bytes a row where it comes from
    };
    struct Counts {
        long queued = 0;     // pictures the encoder took
        long written = 0;    // encoded pictures in the file
        long repeats = 0;    // of queued: a picture taken again to fill a place
        long full = 0;       // times the encoder had no room
        long dropped = 0;    // places given up on (the file is short by these)
        double copyMs = 0;   // in all
        size_t bytes = 0;
    };

    ~Eye();
    bool Open(const std::string &path, const Size &size, int fps, int bitrate, std::string &err);
    int encodedWidth() const { return encodedWidth_; }

    // The first picture this takes is the camera's number `seq`; earlier ones are let go.
    void Begin(uint32_t seq);
    bool begun() const { return begun_; }
    // The camera's picture number `seq` (NV12 as Size says).
    void Take(uint32_t seq, const uint8_t *data);
    // Write what the encoder has finished.
    void Drain();
    // Wait up to waitMs for the pictures still in the encoder, and close the file.
    void Finish(int waitMs);

    const Counts &counts() const { return counts_; }

  private:
    bool Put(const uint8_t *data);

    irisenc::Encoder enc_;
    FILE *file_ = nullptr;
    Size size_;
    int encodedWidth_ = 0, fps_ = 60;
    bool begun_ = false;
    uint32_t first_ = 0;
    long next_ = 0;   // the place the next picture fills, counted from the first
    Counts counts_;
};

}  // namespace camgrab
