// Two hands Meta's Quest model leads (track/trackerquest.cpp) on one real hand. Each led hand's next crops come
// from its own points, so once one slides onto the other hand (hands crossing or touching) both stay there: the
// tracker then counts two hands and never looks for the one that was left. Which to drop is told here.
#pragma once

#include "geom.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <utility>
#include <vector>

class StackedHands {
public:
    struct Hand {
        int id = 0;
        const V3 *pts = nullptr;   // 21, head frame
        int frames = 0;            // how long it has been tracked
        double doubt = 0;          // the model's uncertainty (m)
    };
    // Stacked hands' points are the same model's on the same crops, so they all but coincide. Two real hands
    // palm to palm are further apart than this, point for point.
    static constexpr double kApart = 0.015;         // m, mean over the points
    static constexpr int64_t kForNs = 150'000'000;  // this long without a break
    // The model reads a hand as the wrong side with more doubt: a hand this much more doubtful than the other
    // goes, else the one tracked for less time.
    static constexpr double kDoubtRatio = 1.25;

    static double apart(const V3 a[21], const V3 b[21]) {
        double d = 0;
        for (int k = 0; k < 21; ++k) d += norm(a[k] - b[k]) / 21;
        return d;
    }

    // The hands to forget, of those led this step.
    std::vector<int> step(const std::vector<Hand> &hands, int64_t t_ns) {
        std::map<std::pair<int, int>, Pair> now;
        std::vector<int> drop;
        const auto dropped = [&](int id) { return std::find(drop.begin(), drop.end(), id) != drop.end(); };
        for (size_t i = 0; i < hands.size(); ++i)
            for (size_t j = i + 1; j < hands.size(); ++j) {
                const bool order = hands[i].id < hands[j].id;
                const Hand &a = order ? hands[i] : hands[j], &b = order ? hands[j] : hands[i];
                if (dropped(a.id) || dropped(b.id) || apart(a.pts, b.pts) > kApart) continue;
                const std::pair<int, int> key{a.id, b.id};
                const auto was = pairs_.find(key);
                Pair p = was != pairs_.end() ? was->second : Pair{t_ns, 0, 0};
                p.doubt_a += a.doubt, p.doubt_b += b.doubt;
                if (t_ns - p.since < kForNs)
                    now[key] = p;
                else if (p.doubt_a > kDoubtRatio * p.doubt_b)
                    drop.push_back(a.id);
                else if (p.doubt_b > kDoubtRatio * p.doubt_a)
                    drop.push_back(b.id);
                else
                    drop.push_back(a.frames >= b.frames ? b.id : a.id);
            }
        pairs_ = std::move(now);
        return drop;
    }

private:
    struct Pair {
        int64_t since;
        double doubt_a, doubt_b;   // summed since then
    };
    std::map<std::pair<int, int>, Pair> pairs_;   // the pairs on one spot at the last step
};
