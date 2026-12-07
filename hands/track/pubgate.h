// Which tracked hands ft-hands passes on (publishes, and its gestures see): a hand it can't place with
// confidence is left out, so readers see it lost, rather than drawn somewhere it isn't (user, 2026-12-07:
// "when one of the hands gets lost ... it causes the hand to float off into space ... if there isn't a high
// degree of confidence that a hand is tracked, the hand should just stop tracking"; "rejecting impossible hand
// poses and teleportation"). On a recording of a hand going under a desk, a hand one camera saw jumped
// 10-20 cm back and forth each frame (one-view depth), and hands that lived a fraction of a second came and
// went at eye height, swapping sides.
//
// A hand is left out:
//   new          until it has been tracked confirm_s and two cameras have seen it (one view's depth is a
//                guess, and a ghost rarely gets that far);
//   teleport     its palm this frame is more than jump_m from where its own motion put it (the last palm
//                moved on by its velocity), within max_gap_s of the frame before: a real hand moving fast
//                moves smoothly, a misplaced one jumps;
//   unreachable  its palm more than reach_max_m from the head, or nearer than reach_min_m;
//   misfit       its size (Hand::scale) outside [scale_min, scale_max] of the model's average hand;
// and after a teleport, unreachable or misfit frame it stays out until settle_s of frames with none.
// The points judged are the ones published (the fitted skeleton's, else the filtered landmarks), in the head
// frame. Header-only, and it takes any hand type with Hand's id, scale, nviews, fit and smooth (tracker.h's
// Hand in ft-hands), so hands/tests/pubgate_test.cpp drives it with made-up hands and no models.
#pragma once

#include "geom.h"

#include <cstdint>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

struct PubGateParams {
    double confirm_s = 0.10;
    double jump_m = 0.10, max_gap_s = 0.15;
    double reach_max_m = 1.0, reach_min_m = 0.10;
    double scale_min = 0.75, scale_max = 1.30;
    double settle_s = 0.15;
};

class PubGate {
public:
    explicit PubGate(const PubGateParams &p = {}) : p_(p) {}

    // This step's hands (Tracker::step's) -> the ones to pass on. log gets a line when a hand is left out or
    // let back in, with why.
    template <class H>
    std::vector<const H *> filter(const std::vector<const H *> &hands, int64_t t_ns) {
        const double t = t_ns / 1e9;
        std::vector<const H *> out;
        std::map<int, State> next;
        for (const H *h : hands) {
            const auto it = state_.find(h->id);
            State s = it != state_.end() ? it->second : State{t};
            const V3 palm = Palm(*h);
            std::string why;
            const double reach = norm(palm);
            if (reach > p_.reach_max_m || reach < p_.reach_min_m) {
                why = Say("unreachable: %.2f m from the head", reach);
            } else if (h->scale < p_.scale_min || h->scale > p_.scale_max) {
                why = Say("misfit: hand size x%.2f", h->scale);
            } else if (s.seen && t - s.last_t <= p_.max_gap_s) {
                const V3 expected = s.palm + s.vel * (t - s.last_t);
                const double off = norm(palm - expected);
                if (off > p_.jump_m) why = Say("teleport: %.2f m off its course", off);
            }
            // its velocity from frames that weren't a jump (a jump's would carry the next frame off too)
            if (s.seen && why.empty() && t - s.last_t > 1e-4 && t - s.last_t <= p_.max_gap_s)
                s.vel = s.vel * 0.5 + (palm - s.palm) * (0.5 / (t - s.last_t));
            else if (!why.empty() || !s.seen || t - s.last_t > p_.max_gap_s)
                s.vel = {0, 0, 0};
            s.palm = palm, s.last_t = t, s.seen = true;
            if (!why.empty()) s.bad_t = t, s.why = why;
            if (h->nviews >= 2) s.stereo = true;

            const bool settled = t - s.bad_t >= p_.settle_s;
            const bool show = settled && s.stereo && t - s.first_t >= p_.confirm_s;
            if (show) out.push_back(h);
            const std::string reason = !settled ? s.why : !s.stereo ? std::string("new: one camera only") : "";
            if (show && !s.shown && s.out_t >= 0) log.push_back(Say("hand %d back after %.2f s", h->id, t - s.out_t));
            if (!show && s.shown) log.push_back(Say("hand %d left out (", h->id) + reason + ")"), s.out_t = t;
            if (!show && !s.shown && !s.said && !reason.empty() && s.out_t < 0)
                log.push_back(Say("hand %d not passed on (", h->id) + reason + ")"), s.said = true;
            s.shown = show;
            next[h->id] = s;
        }
        state_ = std::move(next);   // a hand the tracker no longer has starts over if its id comes back
        return out;
    }

    std::vector<std::string> log;   // since the caller last cleared it

    template <class H>
    static V3 Palm(const H &h) {
        const V3 *p = h.fit.valid ? h.fit.pts : h.smooth;
        return (p[0] + p[5] + p[9] + p[13] + p[17]) * 0.2;
    }

private:
    struct State {
        double first_t = 0, last_t = 0, bad_t = -1e9, out_t = -1;
        V3 palm{}, vel{};
        bool seen = false, stereo = false, shown = false, said = false;
        std::string why;
        State() = default;
        explicit State(double t) : first_t(t) {}
    };
    template <class... A>
    static std::string Say(const char *fmt, A... a) {
        char b[160];
        std::snprintf(b, sizeof b, fmt, a...);
        return b;
    }
    PubGateParams p_;
    std::map<int, State> state_;
};
