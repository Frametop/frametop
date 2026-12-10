// A hand lost behind another (palm over palm, hands crossing): the cameras get it back beside the hand that covers
// it, wherever that has gone since, so the palm search looks around that hand. Where it was itself says little:
// that spot is the covering hand's, which Tracker's lost hands (Tracker::set_reacquire) take as it being found.
#pragma once

#include "geom.h"

#include <cstdint>
#include <vector>

class HiddenHand {
public:
    struct Seen {
        int id = 0;
        V3 palm{};   // head frame
    };
    static constexpr double kNear = 0.20;             // m, palm to palm: lost this near a hand is behind it
    static constexpr int64_t kForNs = 5'000'000'000;   // looked for this long

    // A hand was lost, its palm last at PALM, with these tracked.
    void lost(V3 palm, const std::vector<Seen> &tracked, int64_t t_ns) {
        double best = kNear;
        for (const Seen &s : tracked)
            if (norm(s.palm - palm) < best) best = norm(s.palm - palm), behind_ = s.id, t_ns_ = t_ns;
    }

    // The hand to look around, of those tracked now, or null: none is hidden, or it's back (two are tracked), or
    // the one it's behind is gone too.
    const Seen *around(const std::vector<Seen> &tracked, int64_t t_ns) {
        if (behind_ && tracked.size() == 1 && tracked[0].id == behind_ && t_ns - t_ns_ <= kForNs) return &tracked[0];
        behind_ = 0;
        return nullptr;
    }

private:
    int behind_ = 0;   // the covering hand's id; 0: no hand is hidden
    int64_t t_ns_ = 0;
};
