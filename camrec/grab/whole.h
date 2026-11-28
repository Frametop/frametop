// Whether the cameras' buffers hold whole pictures.
//
// With SteamVR's 2x2 binning on, a camera writes a half-size picture into the top left quarter
// of each buffer and leaves the rest as it was, so a recording of the whole buffer would be an
// old picture with a small live one in its corner. A camera's noise changes every byte of a
// live picture from one to the next, so this watches a few places outside that quarter in each
// buffer: if none has changed by the time every buffer has come round a few times, the
// pictures aren't whole.
#pragma once

#include <cstdint>
#include <cstring>

namespace camgrab {

class Whole {
  public:
    enum class Answer { kUnknown, kYes, kNo };

    void Size(int width, int height, int pitch) {
        const int rows[kPlaces] = {height / 4, height * 3 / 4, height * 3 / 4, height * 5 / 8};
        const int cols[kPlaces] = {width * 3 / 4, width / 4, width * 3 / 4, width * 5 / 8};
        for (int i = 0; i < kPlaces; ++i) at_[i] = size_t(rows[i]) * pitch + cols[i];
    }

    Answer Look(int eye, int index, const uint8_t *data) {
        if (answer_ != Answer::kUnknown || index < 0 || index >= kMaxIndex) return answer_;
        Seen &seen = seen_[eye & 1][index];
        uint64_t now[kPlaces];
        for (int i = 0; i < kPlaces; ++i) memcpy(&now[i], data + at_[i], sizeof(now[i]));
        if (seen.have) {
            if (memcmp(now, seen.words, sizeof(now)) != 0) answer_ = Answer::kYes;
            else if (++same_ >= kSameIsNo) answer_ = Answer::kNo;
        }
        memcpy(seen.words, now, sizeof(now));
        seen.have = true;
        return answer_;
    }

  private:
    static constexpr int kPlaces = 4, kMaxIndex = 32;
    static constexpr int kSameIsNo = 64;   // two rounds of both cameras' 16 buffers
    struct Seen {
        bool have = false;
        uint64_t words[kPlaces];
    };
    size_t at_[kPlaces] = {};
    Seen seen_[2][kMaxIndex];
    int same_ = 0;
    Answer answer_ = Answer::kUnknown;
};

}  // namespace camgrab
