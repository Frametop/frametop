#include "fingers.h"

#include "layout.h"

#include <algorithm>
#include <cmath>

namespace desk {

namespace {
constexpr size_t kHistory = 12;
constexpr int64_t kPressNs = 250'000'000;   // the model names a key a few frames after the finger came down
}  // namespace

void Fingers::step(int64_t ns, const Hand hands[2], const Board &b) {
    for (int t = 0; t < kTips; ++t) {
        const Hand &h = hands[t / kDigits];
        if (!h.seen) continue;
        tips_[t].push_back({ns, b.mm(h.pts[static_cast<size_t>(t % kDigits)])});
        if (tips_[t].size() > kHistory) tips_[t].erase(tips_[t].begin());
    }
}

void Fingers::clear() {
    for (auto &t : tips_) t.clear();
}

void Fingers::lowered(float by) {
    for (auto &t : tips_)
        for (Tip &p : t) p.mm.z -= by;
}

int Fingers::pressed(int64_t ns, int vk, Vec3 &at) const {
    const KeyPlace *key = key_place(vk);
    int best = -1;
    float best_score = 1e9f;
    for (int t = 0; t < kTips; ++t) {
        if (tips_[t].empty() || ns - tips_[t].back().ns > 80'000'000) continue;
        const Tip *deep = nullptr;
        float high = 1e9f;
        for (const Tip &p : tips_[t]) {
            if (ns - p.ns > kPressNs) continue;
            if (!deep || p.mm.z >= deep->mm.z) deep = &p;
            high = std::min(high, p.mm.z);
        }
        if (!deep) continue;
        float score;
        if (key) {   // the fingertip nearest the key, where it pressed
            score = off_key(vk, deep->mm.x, deep->mm.y) + 0.01f * std::hypot(deep->mm.x - key->at.x, deep->mm.y - key->at.y);
            if (score > 35) continue;
        } else {     // an arrow or Esc, whose places aren't known: the right hand's finger that came down furthest
            if (t < kDigits || deep->mm.z - high < kLiftMm) continue;
            score = high - deep->mm.z;
        }
        if (score < best_score) best_score = score, best = t, at = deep->mm;
    }
    if (best < 0) return -1;
    const Vec3 &now = tips_[best].back().mm;
    if (at.z - now.z > kLiftMm) return -1;   // lifted again already
    at.x = now.x, at.y = now.y;   // sliding away counts from here: a finger still arriving has moved on since its lowest
    return best;
}

float Fingers::raised(int tip, float pressed_z) const {
    // Up fast (against where it was lately), or clearly above where it pressed. Not against its lowest point since:
    // tracking noise pushes that ever deeper, and a finger resting still would look lifted after a few seconds.
    std::vector<float> z;
    for (const Tip &p : tips_[tip]) z.push_back(p.mm.z);
    if (z.empty()) return 1e9f;
    const float now = z.back();
    const auto low = z.begin() + static_cast<long>(z.size() * 3 / 4);
    std::nth_element(z.begin(), low, z.end());
    return std::max(*low - now, pressed_z - now - kLiftMm);
}

}  // namespace desk
