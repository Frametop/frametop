#include "eye.h"

#include <cerrno>
#include <cstring>
#include <poll.h>
#include <time.h>

namespace camgrab {
namespace {

// A picture fills at most this many places (its own and the ones before it nobody filled), so
// one late stretch is made up over the next pictures, not in one go.
constexpr long kPutsATake = 3;
// Places behind after which the oldest are given up on (5 s at 60 a second).
constexpr long kMaxBehind = 300;

double NowMs() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

}  // namespace

Eye::~Eye() {
    if (file_) fclose(file_);
}

bool Eye::Open(const std::string &path, const Size &size, int fps, int bitrate, std::string &err) {
    size_ = size;
    fps_ = fps;
    encodedWidth_ = (size.width + irisenc::kWidthStep - 1) / irisenc::kWidthStep * irisenc::kWidthStep;
    irisenc::Config cfg;
    cfg.width = encodedWidth_;
    cfg.height = size.height;
    cfg.fps = fps;
    cfg.bitrate = bitrate;
    cfg.keyframeEvery = fps;
    if (!enc_.Open(cfg, err)) return false;
    if (enc_.format() != irisenc::Format::kNv12) return err = "the encoder takes no NV12 here", false;
    file_ = fopen(path.c_str(), "wb");
    if (!file_) return err = path + ": " + strerror(errno), false;
    return true;
}

void Eye::Begin(uint32_t seq) {
    first_ = seq;
    begun_ = true;
}

bool Eye::Put(const uint8_t *data) {
    int slot = -1;
    uint8_t *out = enc_.Map(slot);
    if (!out) return ++counts_.full, false;
    const double t0 = NowMs();
    const int w = size_.width, h = size_.height, pad = encodedWidth_ - w;
    const size_t stride = size_t(enc_.stride());
    uint8_t *chroma = out + enc_.chroma();
    for (int y = 0; y < h; ++y) {
        const uint8_t *row = data + size_t(y) * size_.pitch;
        uint8_t *to = out + size_t(y) * stride;
        memcpy(to, row, w);
        memset(to + w, row[w - 1], pad);
    }
    for (int y = 0; y < h / 2; ++y) {
        uint8_t *to = chroma + size_t(y) * stride;
        memcpy(to, data + size_t(h + y) * size_.pitch, w);
        memset(to + w, 128, pad);
    }
    counts_.copyMs += NowMs() - t0;
    if (!enc_.Queue(slot, int64_t(next_) * 1000000 / fps_)) return false;
    ++counts_.queued;
    ++next_;
    return true;
}

void Eye::Take(uint32_t seq, const uint8_t *data) {
    if (!begun_ || int32_t(seq - first_) < 0) return;
    const long place = long(seq - first_);
    if (place < next_) return;   // the camera's count went back: its stream restarted
    if (place - next_ > kMaxBehind) {
        counts_.dropped += place - next_ - kMaxBehind;
        next_ = place - kMaxBehind;
    }
    for (long n = 0; n < kPutsATake && next_ <= place; ++n) {
        const bool repeat = next_ < place;
        if (!Put(data)) break;
        counts_.repeats += repeat;
    }
    Drain();
}

void Eye::Drain() {
    irisenc::Unit unit;
    while (enc_.isOpen() && enc_.Dequeue(unit)) {
        fwrite(unit.data, 1, unit.size, file_);
        ++counts_.written;
        counts_.bytes += unit.size;
    }
}

void Eye::Finish(int waitMs) {
    for (const double until = NowMs() + waitMs; counts_.written < counts_.queued && NowMs() < until;) {
        pollfd pf = {enc_.fd(), POLLIN, 0};
        poll(&pf, 1, 20);
        Drain();
    }
    enc_.Close();
    if (file_) fclose(file_);
    file_ = nullptr;
}

}  // namespace camgrab
