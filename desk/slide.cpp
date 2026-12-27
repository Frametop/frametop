#include "slide.h"

#include "layout.h"

#include <algorithm>
#include <cmath>

namespace desk {

namespace {
// In normal typing a thumb hardly ever slides 15 mm along the bar, still down and level. Highlighting by accident does
// no harm, so Backspace takes less.
constexpr float kStartSpaceMm = 15, kStartBackMm = 9, kLetterMm = 3, kWordMm = 12;
}  // namespace

void Slide::typed(int64_t ns, int vk, const Fingers &f) {
    clear();
    if (vk != kSpace && vk != kBackspace) return;
    Vec3 at;
    const int tip = f.pressed(ns, vk, at);
    if (tip < 0) return;
    vk_ = vk, tip_ = tip, at_ = at, from_ = f.past(tip).back().mm, last_ = ns;
}

void Slide::highlight(int words, bool shift, std::vector<Key> &out) {
    if (words == words_) return;
    if (!words) {   // the right arrow drops the highlight and leaves the cursor where the slide began
        out.push_back({Key::Tap, kRight});
    } else {
        out.push_back({Key::Down, kCtrl});
        if (!shift) out.push_back({Key::Down, kShift});
        for (int i = words_; i != words; i += words > i ? 1 : -1) out.push_back({Key::Tap, words > i ? kLeft : kRight, true});
        if (!shift) out.push_back({Key::Up, kShift});
        out.push_back({Key::Up, kCtrl});
    }
    words_ = words;
}

void Slide::step(int64_t ns, const Fingers &f, bool shift, std::vector<Key> &out) {
    if (!vk_) return;
    const auto &past = f.past(tip_);
    if (past.empty() || ns - past.back().ns > 100'000'000) return clear();   // its hand is lost
    if (past.back().ns != ns) return;
    const Vec3 now = past.back().mm;
    const float up = f.raised(tip_, at_.z), dt = std::clamp(static_cast<float>(ns - last_) * 1e-9f, 0.001f, 0.1f);
    last_ = ns;
    lifted_ = up > Fingers::kLiftMm ? lifted_ + 1 : 0;
    if (lifted_ >= 2) return clear();
    const bool space = vk_ == kSpace;
    const float start = space ? kStartSpaceMm : kStartBackMm;
    if (!on_) {
        auto follow = [&](float &a, float b, float mm_s) { a += std::clamp(b - a, -mm_s * dt, mm_s * dt); };
        follow(from_.x, now.x, 8), follow(from_.y, now.y, 8);   // a resting thumb wanders; a slide is quicker
        follow(from_.z, now.z, 10);                             // and a finger sinks in a little after it pressed
        deep_ = std::max(deep_, now.z);
        const float dx = now.x - from_.x, dy = std::fabs(now.y - from_.y);
        const bool far = (space ? std::fabs(dx) : -dx) >= start && dy <= std::fabs(dx) * (space ? 0.5f : 1.0f);
        if (far && !space && deep_ - now.z > 6) return clear();   // a tapped Backspace: the finger is on its way back
        if (!far || std::fabs(now.z - from_.z) > 6) {
            far_ = 0;
            return;
        }
        if (++far_ < 2) return;   // a single frame may be a tracking glitch
        on_ = true, x_ = now.x, moved_ = ns;
        if (!space) highlight(1, shift, out);
        return;
    }
    const float dx = now.x - x_;
    x_ = now.x;
    if (up > 3) return;   // lifting off moves it sideways too
    if (std::fabs(dx) > 30 * dt) moved_ = ns;
    if (space) {
        part_ += dx * std::clamp(std::fabs(dx) / dt / 100, 1.0f, 2.0f) / kLetterMm;
        if (!moved_cursor_ && std::fabs(part_) >= 1) {   // only now the Space goes: a slide that moved nothing typed it
            moved_cursor_ = true;
            Key back{Key::Tap, kBackspace};
            back.untype = true;
            out.push_back(back);
        }
        for (; part_ >= 1; part_ -= 1) out.push_back({Key::Tap, kRight, shift});
        for (; part_ <= -1; part_ += 1) out.push_back({Key::Tap, kLeft, shift});
    } else {
        const float far = (from_.x - now.x - start) / kWordMm + 1;
        const int more = static_cast<int>(std::floor(far)), less = static_cast<int>(std::floor(far + 0.25f));   // (slack between two)
        highlight(std::max(0, more > words_ ? more : less < words_ ? less : words_), shift, out);
    }
}

void Slide::filter(int64_t ns, const Fingers &f, std::vector<Key> &keys, size_t first) {
    if (!on_) return;
    const Vec3 tip = f.past(tip_).empty() ? at_ : f.past(tip_).back().mm;
    for (size_t i = first; i < keys.size();) {
        if (keys[i].kind != Key::Tap) {
            ++i;
            continue;
        }
        if (off_key(keys[i].vk, tip.x, tip.y) >= 15 || ns - moved_ > 300'000'000) return clear();   // typing again
        keys.erase(keys.begin() + static_cast<long>(i));
    }
}

}  // namespace desk
