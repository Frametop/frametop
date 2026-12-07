// Whether hand tracking runs, as the hand controllers see it: ft-hands publishes a frame on every
// step it takes, with hands or without (at least about once a second), and nothing while it's
// parked or stopped.
//
// It answers slowly on purpose. Each answer that changes connects or drops both hand controllers,
// and each of those moves a hand role, which reloads every SteamVR app's input bindings (SteamVR
// refuses the compositor's after about 185). ft-hands restarts with SteamVR, waits for its cameras
// and parks when the headset comes off, so its frames come and go in bursts: the first try
// followed each gap and moved the hand roles six times in the 20 s after a SteamVR restart. So
// tracking starts counting once frames have come steadily (no gap of kGapS) for kUpS, and stops
// only after kDownS with none.
//
// Header only and free of OpenVR, so pointer/tests/handtracking-test.cpp drives it.
#pragma once

namespace fthand {

class TrackerWatch {
public:
    static constexpr double kGapS = 2.0;    // no frame this long breaks a steady run
    static constexpr double kUpS = 5.0;     // a steady run this long: tracking runs
    static constexpr double kDownS = 60.0;  // no frame this long: tracking stopped

    // A new frame from ft-hands at `now` (monotonic seconds).
    void Frame(double now) {
        if (now - lastAt_ >= kGapS) runFrom_ = now;
        lastAt_ = now;
    }

    // Whether tracking runs at `now`; changed() says whether this call changed the answer.
    bool Running(double now) {
        const bool was = running_;
        if (now - lastAt_ >= kDownS) running_ = false;
        else if (now - lastAt_ < kGapS && now - runFrom_ >= kUpS) running_ = true;
        changed_ = running_ != was;
        return running_;
    }
    bool changed() const { return changed_; }

private:
    double lastAt_ = -1e9, runFrom_ = -1e9;
    bool running_ = false, changed_ = false;
};

}  // namespace fthand
