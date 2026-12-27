#include "board.h"

#include "layout.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace desk {

namespace {
constexpr int kFingers[4] = {1, 2, 3, 4};
constexpr float kSinkMm = 10;   // fingertips that keep going this far below the keyboard pull it down

// The fingertips' spread in height (mm), and how far the back of the hand is from facing up (degrees).
void flatness(const HandPoints &p, bool right, float &tips, float &palm) {
    float lo = 1e9f, hi = -1e9f;
    for (int t : kFingers) lo = std::min(lo, p[t].y), hi = std::max(hi, p[t].y);
    tips = (hi - lo) * 1000;
    const Vec3 n = cross(p[kIndexKnuckle] - p[kWrist], p[kLittleKnuckle] - p[kWrist]);
    const float len = length(n), c = len > 0 ? n.y / len * (right ? -1.0f : 1.0f) : -1.0f;
    palm = std::acos(std::clamp(c, -1.0f, 1.0f)) * 57.29578f;
}
}  // namespace

float tips_height(const HandPoints &p) {
    float h = 0;
    for (int t : kFingers) h += p[t].y * 250;
    return h;
}

Board Board::level(Vec3 origin, Vec3 along) {
    along.y = 0;
    const float n = length(along);
    Board b;
    b.valid = true;
    b.origin = origin;
    b.x = n < 1e-6f ? Vec3{1, 0, 0} : along * (1 / n);
    b.y = {-b.x.z, 0, b.x.x};
    b.z = {0, -1, 0};
    return b;
}

Board Board::under(const Vec3 index[2], const Vec3 thumb[2], const Vec3 little[2]) {
    constexpr float kSpaceToHome = -0.045125f;   // the thumbs rest on the space bar, this far nearer you than G and H
    const Vec3 mid = (index[0] + index[1]) * 0.5f, bar = (thumb[0] + thumb[1]) * 0.5f;
    Board b = level(mid, little[1] - little[0]);
    b.origin = mid + b.y * (dot(b.y, bar - mid) + kSpaceToHome);
    return b;
}

bool FlatHands::step(int64_t ns, const Hand hands[2], Board &out) {
    missing_ = "";
    if (!hands[0].seen || !hands[1].seen) {
        missing_ = "both hands";
    } else {
        for (int h = 0; h < 2; ++h) {
            float tips, palm;
            flatness(hands[h].pts, h == 1, tips, palm);
            if (palm > lim_.palm_deg) missing_ = "palms down";
            else if (tips > lim_.tips_mm && !*missing_) missing_ = "fingers flat";
        }
        if (!*missing_ && length(hands[0].pts[kThumbTip] - hands[1].pts[kThumbTip]) * 1000 > lim_.thumbs_mm)
            missing_ = "hands together";
    }
    if (*missing_) {
        reset();
        return false;
    }
    bool moved = !since_;
    for (int h = 0; h < 2 && !moved; ++h)
        moved = length(hands[h].pts[kWrist] - wrist_[h]) * 1000 > lim_.still_mm ||
                std::fabs(tips_height(hands[h].pts) - height_[h]) > lim_.settle_mm;
    if (moved) {
        since_ = ns, used_ = false, frames_ = 0;
        for (int h = 0; h < 2; ++h) {
            wrist_[h] = hands[h].pts[kWrist], height_[h] = tips_height(hands[h].pts);
            index_[h] = thumb_[h] = little_[h] = {};
        }
    }
    if (used_) return false;
    for (int h = 0; h < 2; ++h) {
        index_[h] = index_[h] + hands[h].pts[kIndexTip];
        thumb_[h] = thumb_[h] + hands[h].pts[kThumbTip];
        little_[h] = little_[h] + hands[h].pts[kLittleTip];
    }
    ++frames_;
    if (progress(ns) < 1) return false;
    used_ = true;
    const float k = 1 / static_cast<float>(frames_);
    for (int h = 0; h < 2; ++h) index_[h] = index_[h] * k, thumb_[h] = thumb_[h] * k, little_[h] = little_[h] * k;
    out = Board::under(index_, thumb_, little_);
    return true;
}

float FlatHands::progress(int64_t ns) const {
    return since_ ? std::clamp(static_cast<float>(ns - since_) * 1e-9f / lim_.rest_s, 0.0f, 1.0f) : 0.0f;
}

float DeskHeight::pressed(float down) {
    presses_.push_back(down);
    if (presses_.size() > 24) presses_.erase(presses_.begin());
    if (!knows() || --wait_ > 0) return 0;
    std::vector<float> z = presses_;
    std::sort(z.begin(), z.end());
    const auto q = static_cast<long>(z.size() / 4);   // the middle half: one hand is often tracked a little lower
    const float mid = std::accumulate(z.begin() + q, z.end() - q, 0.0f) / static_cast<float>(z.size() - 2 * static_cast<size_t>(q));
    if (std::fabs(mid) <= 4) return 0;
    wait_ = 12;   // one step at a time, not up and down
    return mid;
}

float DeskHeight::watch(int64_t ns, int hand, const Board &b, const HandPoints &p) {
    constexpr float kNearMm = 15, kTooDeepMm = 45;   // from hovering just above the desk to a hand under it
    float deepest = -1e9f;
    for (int t : kFingers) {
        const Vec3 at = b.mm(p[t]);
        if (std::fabs(at.x) <= 300 && std::fabs(at.y) <= 60) deepest = std::max(deepest, at.z);
    }
    auto &past = deep_[hand];
    if (deepest < -kNearMm) return 0;
    if (deepest > kTooDeepMm) return past.clear(), 0;
    if (!past.empty() && ns - past.back().first > 500'000'000) past.clear();
    past.push_back({ns, deepest});
    while (ns - past.front().first > 3'000'000'000) past.erase(past.begin());
    if (ns - past.front().first < 1'500'000'000) return 0;
    std::vector<float> z;
    for (const auto &d : past) z.push_back(d.second);
    const auto at = z.begin() + static_cast<long>(z.size() * 85 / 100);
    std::nth_element(z.begin(), at, z.end());
    if (*at <= (knows() ? 2 : 1) * kSinkMm) return 0;   // the presses know better, unless it's far off
    return *at - kSinkMm / 2;   // a pressing fingertip sits a little below a resting one
}

void DeskHeight::moved(float down) {
    for (float &z : presses_) z -= down;
    for (auto &d : deep_) d.clear();
}

void DeskHeight::reset() { presses_.clear(), wait_ = 0, moved(0); }

}  // namespace desk
