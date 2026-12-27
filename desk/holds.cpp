// After UmeFrame's held keys and Caps (MIT, github.com/Minty245/UmeFrame, surface_keyboard.cpp).
#include "holds.h"

#include "layout.h"

#include <algorithm>
#include <cmath>

namespace desk {

void Holds::release(std::vector<Key> &out) {
    if (vk_) out.push_back({Key::Up, vk_});
    vk_ = off_ = 0;
}

void Holds::typed(int64_t ns, const Key &k, const Fingers &f, std::vector<Key> &out) {
    release(out);
    const bool holds = k.vk == kBackspace || k.vk == kEnter || (k.vk >= kLeft && k.vk <= kDown);
    if (holds && (tip_ = f.pressed(ns, k.vk, at_)) >= 0) {
        vk_ = k.vk;
        Key down = k;
        down.kind = Key::Down;
        out.push_back(down);
    } else {
        out.push_back(k);
    }
}

void Holds::step(int64_t ns, const Fingers &f, std::vector<Key> &out) {
    if (!vk_) return;
    const auto &past = f.past(tip_);
    if (past.empty() || ns - past.back().ns > 100'000'000) return release(out);
    const Vec3 now = past.back().mm;
    const bool off = f.raised(tip_, at_.z) > Fingers::kLiftMm || std::hypot(now.x - at_.x, now.y - at_.y) > 25;
    off_ = off ? off_ + 1 : 0;
    if (off_ >= 2) release(out);   // two frames in a row: not a glitch
}

void CapsTap::step(int64_t ns, const Fingers &f, bool shift, std::vector<Key> &keys, size_t first) {
    constexpr int64_t kQuick = 400'000'000;
    auto on_shift = [&](int vk) {
        Vec3 at;
        return f.pressed(ns, vk, at) >= 0 && off_key(kShift, at.x, at.y) < 3;
    };
    for (size_t i = first; i < keys.size(); ++i) {
        const Key k = keys[i];
        const bool beside = k.vk == 'A' || k.vk == 'Z' || k.vk == 191 || k.vk == kQuote;
        // Tapped twice near its edge, the model names the key beside Shift too, or instead of it.
        if (taps_ == 1 && k.kind == Key::Tap && beside && ns - shift_at_ <= kQuick && (shift || on_shift(k.vk))) {
            if (!shift && ns - shift_at_ >= 100'000'000) taps_ = 0, keys[i] = {Key::Tap, kCaps};   // the second tap itself
            else keys.erase(keys.begin() + static_cast<long>(i--));
            continue;
        }
        if (k.vk != kShift) {
            if (k.kind != Key::Up) taps_ = 0, shift_at_ = 0;
            continue;
        }
        const bool quick = ns - shift_at_ <= kQuick;
        shift_at_ = ns;
        if (!quick) taps_ = 0;
        else if (k.kind == Key::Up && ++taps_ == 2) {
            taps_ = 0;
            keys.insert(keys.begin() + static_cast<long>(++i), {Key::Tap, kCaps});
        }
    }
}

}  // namespace desk
