// Carries a camera hand's picture along between camera frames, so it moves every display frame.
//
// A camera hand is a picture: it can only change when the cameras take another one, 60 times a second at
// most, while the displays run at 90 Hz or more. Each picture stays up for one display frame, then two, then
// one (60 on 90), so a moving hand steps. ft-handview moves the overlay holding the picture instead, every
// display frame, along the hand's own speed, to where the hand was a fixed time before that frame's photons
// (`lagS`, the usual time from the cameras to the photons). A picture is then never older or younger than
// that on the glass, however its frame fell between vsyncs. Only the whole picture moves, by the palm's
// speed: the fingers still change once a camera frame. Prediction is limited to kSteadyLeadS,
// with a small correction where one picture gives way to the next.
//
// Not near the shared space's things (ft-handview's `amongThings`): what they hide of the hand, and where it
// gives way to Room View round them, is cut into the same picture, and slid past things that stay put
// then snapped back at the next camera frame it jittered (user, 2026-12-12, at FrameSpace's Blocks table).
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace handglide {

// The furthest a picture is carried past its frame, and back before it (the frame came early).
constexpr double kMaxLeadS = 0.020, kMaxBackS = 0.008;
// One missed display slot can leave a 60 Hz picture up for three 90 Hz ticks.
// Allow that extra travel only when consecutive velocity estimates agree.
constexpr double kSteadyLeadS = 0.030;
// Faster than this the palm is taken for a tracking jump, slower for tracking noise: no move.
constexpr double kMaxSpeed = 4.0, kMinSpeed = 0.03;

// A still palm can alternate by a millimetre either side of its centre. At 60 Hz
// that looks fast enough to move both the overlay and the colour lookup. Count
// net travel over the last few exposures so these reversals cancel. A deliberate
// 5 mm move gets full prediction immediately. Each space keeps its own history.
struct Travel {
    double delta[3] = {};
    double Update(const double v[3], double dt) {
        const double keep = std::exp(-dt / .04);
        double squared = 0;
        for (int i = 0; i < 3; ++i) {
            delta[i] = delta[i] * keep + v[i] * dt;
            squared += delta[i] * delta[i];
        }
        return std::clamp((std::sqrt(squared) - .0025) / .0025, 0., 1.);
    }
};

struct Glide {
    Travel travel;
    double moving = 0;
    double vel[3] = {};          // the palm's speed (m/s), smoothed over frames
    double leadLimitS = kMaxLeadS;
    double lagS = 0;             // the cameras to the photons, followed (0: no frame yet)
    double palm[3] = {};         // the last frame's palm, and when its cameras saw it
    int64_t captureNs = 0;
    double correction[3] = {};   // the part of a new picture's jump still to fade out (m)
    int64_t firstNs = 0;         // photons the picture was drawn for

    double Remaining(int64_t photonNs) const {
        return std::exp(-std::max(0.0, (photonNs - firstNs) / 14e6));
    }

    // A new frame drawn: its palm (standing space, m), when its cameras saw it, and the photons it was drawn
    // for (the first vsync that shows it).
    void Frame(const double p[3], int64_t capNs, int64_t aimedNs) {
        // A changed panel can redraw the same exposure. It supplies neither
        // a new velocity nor a new observation of camera-to-display time.
        if (capNs <= 0 || capNs == captureNs) return;
        leadLimitS = kMaxLeadS;
        moving = 0;
        const double dt = (capNs - captureNs) / 1e9;
        if (captureNs > 0 && dt > 0.004 && dt < 0.1) {
            double v[3], speed = 0;
            for (int i = 0; i < 3; ++i) v[i] = (p[i] - palm[i]) / dt, speed += v[i] * v[i];
            speed = std::sqrt(speed);
            if (speed <= kMaxSpeed) moving = travel.Update(v, dt);
            else travel = {};
            if (speed >= kMinSpeed && speed <= kMaxSpeed) {
                double change = 0;
                for (int i = 0; i < 3; ++i) change += (v[i] - vel[i]) * (v[i] - vel[i]);
                const double steady = std::clamp(2.0 - 5.0 * std::sqrt(change) / speed, 0.0, 1.0);
                leadLimitS += (kSteadyLeadS - kMaxLeadS) * steady;
            }
            // Glide smooths the speed, but the next picture can still land a few mm away
            // from where that speed took the last one. Ease out just that discrepancy over
            // the next display ticks. A steady sweep needs no correction.
            if (speed <= kMaxSpeed && dt < .05) {
                const double keep = Remaining(aimedNs);
                double squared = 0;
                for (int i = 0; i < 3; ++i) {
                    correction[i] = correction[i] * keep + .45 * (vel[i] - v[i]) * dt;
                    squared += correction[i] * correction[i];
                }
                constexpr double limit = .003;
                if (squared > limit * limit)
                    for (double &x : correction) x *= limit / std::sqrt(squared);
            } else correction[0] = correction[1] = correction[2] = 0;
            const double k = speed > kMaxSpeed ? 0 : 0.6;   // a jump: start over from still
            for (int i = 0; i < 3; ++i) vel[i] = speed > kMaxSpeed ? 0 : vel[i] + (v[i] - vel[i]) * k;
        } else {
            travel = {};
            vel[0] = vel[1] = vel[2] = 0;   // the first frame, or one after a gap
            correction[0] = correction[1] = correction[2] = 0;
        }
        firstNs = aimedNs;
        const double lag = (aimedNs - capNs) / 1e9;
        if (lag > 0 && lag < 0.2) lagS = lagS > 0 ? lagS + (lag - lagS) * 0.05 : lag;
        for (int i = 0; i < 3; ++i) palm[i] = p[i];
        captureNs = capNs;
    }

    // How far to move the picture drawn from the frame its cameras saw at CAP_NS (m, standing space) for
    // photons at PHOTON_NS: its speed times how much later than lagS after CAP_NS that is.
    void Shift(int64_t capNs, int64_t photonNs, double out[3]) const {
        out[0] = out[1] = out[2] = 0;
        if (capNs <= 0 || lagS <= 0) return;
        const double speed = std::sqrt(vel[0] * vel[0] + vel[1] * vel[1] + vel[2] * vel[2]);
        if (speed < kMinSpeed) return;
        const double lead = std::clamp((photonNs - capNs) / 1e9 - lagS, -kMaxBackS, leadLimitS);
        // The previous picture can still be on screen while the new one is drawing.
        const double keep = capNs == captureNs ? Remaining(photonNs) : 0;
        for (int i = 0; i < 3; ++i) out[i] = moving * (vel[i] * lead + correction[i] * keep);
    }

    void Reset() { *this = Glide{}; }
};

}  // namespace handglide
