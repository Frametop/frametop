// The colour cameras' pictures, borrowed from SteamVR.
//
// SteamVR's camera service (XRService) owns the Arcturus module's two cameras and shows them as
// Room View. Its V4L2 buffers hold each picture as the module sends it: 8-bit NV12, the Y rows
// and then the Cb,Cr rows, `pitch` bytes a row (measured 2026-11-28 on SteamOS 0.5.9:
// 2464 x 2464, pitch 3328, 60 a second; the node's own format names the size but not the
// pitch). Open borrows those buffers read-only (pidfd_getfd) and follows the v4l2_dqbuf
// tracepoint, which names the buffer XRService has just been handed whole, the way ft-camd
// follows the tracking cameras (hands/camd). Nothing is written to them, and SteamVR's stream
// isn't touched: Room View goes on as it was.
//
// With SteamVR's 2x2 binning on (camrec/camsize.py) only the top left quarter of a buffer is a
// picture; the rest is whatever was there. Whole (whole.h) tells.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace camgrab {

struct Picture {
    int eye = 0;                    // 0 left, 1 right
    int index = 0;                  // which of the camera's buffers
    uint32_t seq = 0;               // V4L2's count of the camera's frames
    uint64_t timeNs = 0;            // CLOCK_MONOTONIC, when XRService was handed it
    const uint8_t *data = nullptr;  // valid during the call it's given to
};

class Source {
  public:
    Source();
    ~Source();

    // Needs ft-camgrab's privileges (privs.h); nothing after it does. False with `err` when
    // SteamVR isn't running the colour cameras, or their buffers aren't as described above.
    bool Open(std::string &err);

    int width() const { return width_; }
    int height() const { return height_; }
    int pitch() const { return pitch_; }

    // Wait up to timeoutMs and hand each new picture to `on`, in the order they came. False once
    // XRService has gone, or the tracepoint has.
    using OnPicture = std::function<void(const Picture &)>;
    bool Poll(int timeoutMs, const OnPicture &on);
    // Tracepoint samples the kernel dropped: pictures this never saw.
    uint64_t lost() const;

  private:
    struct State;
    std::unique_ptr<State> s_;
    int width_ = 0, height_ = 0, pitch_ = 0;
};

}  // namespace camgrab
