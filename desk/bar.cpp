// The tap is UmeFrame's, from its row of suggested words (MIT, github.com/Minty245/UmeFrame, surface_keyboard.cpp).
#include "bar.h"

#include "layout.h"

#include <algorithm>
#include <cmath>

namespace desk {

namespace {
constexpr int kModifiers[3] = {kCtrl, kAlt, kSuper};
}

int ShortcutBar::down(int64_t ns, const Fingers &f) const {
    for (int h = 0; h < 2; ++h) {
        int low = -1;   // the hand's lowest: with the index on the top row, the middle finger hovers over this one
        for (int t = h * kDigits; t < (h + 1) * kDigits; ++t)
            if (f.now(t, ns) && (low < 0 || f.past(t).back().mm.z > f.past(low).back().mm.z)) low = t;
        if (low < 0) continue;
        const Vec3 p = f.past(low).back().mm;
        if (p.z > -8 && std::fabs(p.y - kBarY) <= kBarH / 2 + 2 && p.x >= kKeysLeft && p.x <= kKeysRight) return low;
    }
    return -1;
}

int ShortcutBar::step(int64_t ns, const Fingers &f) {
    if (ns - tapped_ns_ < 350'000'000) return -1;
    const int t = down(ns, f);
    if (t < 0 || f.past(t).size() < 2) return -1;
    const auto &past = f.past(t);
    const Vec3 p = past.back().mm;
    float high = p.z;
    for (const auto &q : past)
        if (ns - q.ns < 300'000'000) high = std::min(high, q.mm.z);
    if (p.z - high < 12 || std::fabs(p.z - past[past.size() - 2].mm.z) > 4) return -1;
    tapped_ns_ = ns;
    return std::clamp(static_cast<int>((p.x - kKeysLeft) / bar_area(0).w), 0, kBarKeys - 1);
}

void ShortcutBar::tap(int i, std::vector<Key> &out) {
    if (i < 0 || i >= kBarKeys) return;
    if (i < 3) {
        latched_[i] = !latched_[i];
        return;
    }
    const int letter = i == static_cast<int>(Bar::Copy) ? 'C' : i == static_cast<int>(Bar::Paste) ? 'V' : 'Z';
    clear();
    out.push_back({Key::Down, kCtrl});
    out.push_back({Key::Tap, letter});
    out.push_back({Key::Up, kCtrl});
}

void ShortcutBar::apply(std::vector<Key> &keys) {
    if (!any()) return;
    for (size_t i = 0; i < keys.size(); ++i) {
        if (keys[i].vk == kShift || keys[i].kind == Key::Up) continue;
        std::vector<Key> with;
        for (int m = 0; m < 3; ++m)
            if (latched_[m]) with.push_back({Key::Down, kModifiers[m]});
        Key key = keys[i];
        key.kind = Key::Tap;   // a chord is one press, not held
        with.push_back(key);
        for (int m = 2; m >= 0; --m)
            if (latched_[m]) with.push_back({Key::Up, kModifiers[m]});
        keys.erase(keys.begin() + static_cast<long>(i));
        keys.insert(keys.begin() + static_cast<long>(i), with.begin(), with.end());
        // (a held key's Up comes later, for a key that isn't down: DownKeys, relay.h, drops it)
        clear();
        return;
    }
}

}  // namespace desk
