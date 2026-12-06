// When what ft-handview draws reaches the eyes, and how long each step there takes.
//
// A hand drawn now is lit on the displays at a vsync: the first one whose frame the compositor composes
// after the buffer is up, plus SteamVR's time from vsync to photons. ft-handview moves the hands ahead to
// then (handcut::Hands::SetPrediction), and wakes to draw just before that vsync's frame is composed, so
// the time from drawing to photons is as short as the drawing allows (Wake). User, 2026-12-06: the drawn
// hands should feel "extremely quick and snappy", without looking like they run at a low frame rate.
//
// Stages measures the way there, glass to glass, for ft-handview's status line: the cameras to ft-hands'
// publishing a frame (capture_ns to publish_ns, both CLOCK_MONOTONIC), to ft-handview reading it, to a
// buffer drawn from it being up, to its photons; and the whole way, from the newest camera frame a drawn
// hand comes from to its photons (what the prediction covers). It counts buffers that came up too late for
// the vsync they were drawn for, too.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace handtiming {

// SteamVR's display timing: the time since the last vsync, the refresh rate, and the time from vsync to photons.
struct Vsync {
    double sinceS = 0, hz = 90, toPhotonsS = 0;
};

// The compositor takes an overlay's buffer when it composes the frame for a vsync, a little before it.
constexpr double kComposeS = 0.003;

// Seconds from now to the first vsync a buffer up READY_S from now makes.
inline double NextVsync(const Vsync &v, double readyS) {
    const double period = 1 / v.hz;
    return std::max(1.0, std::ceil((v.sinceS + readyS + kComposeS) / period)) * period - v.sinceS;
}

// Seconds from now to that frame's photons.
inline double Photons(const Vsync &v, double readyS) { return NextVsync(v, readyS) + v.toPhotonsS; }

// Seconds from now to start drawing a buffer that takes READY_S to be up, so it's up just before a frame is
// composed: the latest such start at least MIN_S from now.
inline double Wake(const Vsync &v, double readyS, double minS) {
    const double period = 1 / v.hz;
    double t = -v.sinceS - kComposeS - readyS;
    t += std::max(0.0, std::ceil((minS - t) / period)) * period;
    return t;
}

class Stages {
public:
    // A new hands frame read at READ_NS: when its cameras saw it and when ft-hands published it.
    void Read(int64_t captureNs, int64_t publishNs, int64_t readNs) {
        if (captureNs <= 0 || publishNs < captureNs || readNs < publishNs) return;
        tracking_.push_back((publishNs - captureNs) / 1e6), read_.push_back((readNs - publishNs) / 1e6);
    }
    // A buffer up at UP_NS, drawn from the frame its cameras saw at CAPTURE_NS, from TICK_NS (its tick), for
    // photons at PHOTON_NS; LATE: it came up after that frame was composed.
    void Up(int64_t captureNs, int64_t tickNs, int64_t upNs, int64_t photonNs, bool late) {
        draw_.push_back((upNs - tickNs) / 1e6), photons_.push_back((photonNs - upNs) / 1e6);
        if (captureNs > 0) total_.push_back((photonNs - captureNs) / 1e6);
        late_ += late;
    }
    // "tracking A/B, read A/B, drawn A/B, photons A/B, glass to glass A/B ms (median/90th), N late",
    // and starts over.
    std::string Line() {
        char s[256];
        std::snprintf(s, sizeof s, "tracking %s, read %s, drawn %s, photons %s, glass to glass %s ms (median/90th), %d late",
                      Spread(tracking_).c_str(), Spread(read_).c_str(), Spread(draw_).c_str(), Spread(photons_).c_str(),
                      Spread(total_).c_str(), late_);
        for (auto *v : {&tracking_, &read_, &draw_, &photons_, &total_}) v->clear();
        late_ = 0;
        return s;
    }

private:
    static std::string Spread(std::vector<double> &v) {
        if (v.empty()) return "-";
        std::sort(v.begin(), v.end());
        char s[32];
        std::snprintf(s, sizeof s, "%.1f/%.1f", v[v.size() / 2], v[std::min(v.size() - 1, v.size() * 9 / 10)]);
        return s;
    }
    std::vector<double> tracking_, read_, draw_, photons_, total_;
    int late_ = 0;
};

}  // namespace handtiming
