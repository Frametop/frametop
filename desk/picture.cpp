#include "picture.h"

#include "../screens/label.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace desk {

namespace {
constexpr uint8_t kGlass[3] = {18, 20, 26}, kLine[3] = {190, 200, 220}, kWhite[3] = {245, 247, 250}, kDim[3] = {176, 184, 200},
                  kLit[3] = {64, 156, 255}, kBlack[3] = {8, 10, 14};
constexpr float kInset = 0.8f, kRadius = 2.6f;   // mm
}  // namespace

Area Picture::extent(bool pad_right) {
    const Area pad = pad_area(pad_right), handle = handle_area(pad_right);
    const float left = std::min(handle.x - handle.w / 2, pad.x - pad.w / 2) - 2, right = std::max(handle.x + handle.w / 2, pad.x + pad.w / 2) + 2;
    const float top = kBarY - kBarH / 2 - 2, bottom = kKeysBottom + 2;
    return {(left + right) / 2, (top + bottom) / 2, right - left, bottom - top};
}

void Picture::box(const Area &a, float inset, float radius, const Paint &p) {
    const float cx = (a.x - (ext_.x - ext_.w / 2)) * kPxPerMm, cy = (a.y - (ext_.y - ext_.h / 2)) * kPxPerMm;
    const float hw = (a.w / 2 - inset) * kPxPerMm, hh = (a.h / 2 - inset) * kPxPerMm, r = std::min({radius * kPxPerMm, hw, hh});
    const int x0 = std::max(0, static_cast<int>(cx - hw) - 1), x1 = std::min(w_ - 1, static_cast<int>(cx + hw) + 1);
    const int y0 = std::max(0, static_cast<int>(cy - hh) - 1), y1 = std::min(h_ - 1, static_cast<int>(cy + hh) + 1);
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) {
            const float qx = std::fabs(static_cast<float>(x) + 0.5f - cx) - (hw - r), qy = std::fabs(static_cast<float>(y) + 0.5f - cy) - (hh - r);
            const float d = std::hypot(std::max(qx, 0.0f), std::max(qy, 0.0f)) + std::min(std::max(qx, qy), 0.0f) - r;   // outside > 0
            const float in = std::clamp(0.5f - d, 0.0f, 1.0f), edge = std::clamp(1.6f - std::fabs(d + 1.2f), 0.0f, 1.0f);
            if (in <= 0) continue;
            uint8_t *o = &px_[(static_cast<size_t>(y) * static_cast<size_t>(w_) + static_cast<size_t>(x)) * 4];
            const float la = edge * p.line_alpha, alpha = std::max(p.fill_alpha, la) * in, mix = la / std::max(1e-3f, std::max(p.fill_alpha, la));
            for (int c = 0; c < 3; ++c)
                o[c] = static_cast<uint8_t>(static_cast<float>(p.fill[c]) + (static_cast<float>(p.line[c]) - static_cast<float>(p.fill[c])) * mix);
            o[3] = static_cast<uint8_t>(std::lround(alpha * 255));
        }
}

void Picture::text(const char *s, float x, float y, float size, const uint8_t rgb[3], float alpha) {
    if (!*s) return;
    label::Draw(px_.data(), w_, h_, s, static_cast<int>(size * kPxPerMm), static_cast<int>((x - (ext_.x - ext_.w / 2)) * kPxPerMm),
                static_cast<int>((y - (ext_.y - ext_.h / 2)) * kPxPerMm), static_cast<uint8_t>(alpha * 255), rgb);
}

void Picture::key(const KeyPlace &k, const Look &look, bool lit) {
    const Paint glass{{kGlass[0], kGlass[1], kGlass[2]}, 0.42f, {kLine[0], kLine[1], kLine[2]}, 0.62f};
    const Paint bright{{kLit[0], kLit[1], kLit[2]}, 0.85f, {255, 255, 255}, 0.9f};
    Area at = k.at;
    if (k.vk == kSpace) at.y = 38, at.h = 19;   // (its key reaches further down than it's drawn)
    box(at, kInset, kRadius, lit ? bright : glass);
    const uint8_t *ink = lit ? kBlack : kWhite;
    const size_t n = std::char_traits<char>::length(k.label);
    if (*k.shifted) {
        text(look.shift ? k.label : k.shifted, at.x, at.y - 4.4f, 4.2f, lit ? kBlack : kDim, 0.9f);
        text(look.shift ? k.shifted : k.label, at.x, at.y + 3.0f, 6.2f, ink, 1);
    } else if (n == 1) {
        const bool upper = look.shift != look.caps;
        const char low[2] = {static_cast<char>(k.label[0] + 32), 0};
        text(upper ? k.label : low, at.x, at.y, 8, ink, 1);
    } else {
        text(k.label, at.x, at.y, 4.6f, ink, 1);
    }
}

void Picture::base(const Look &look) {
    ext_ = extent(look.pad_right);
    w_ = static_cast<int>(ext_.w * kPxPerMm) / 8 * 8, h_ = static_cast<int>(ext_.h * kPxPerMm) / 8 * 8;
    px_.assign(static_cast<size_t>(w_) * static_cast<size_t>(h_) * 4, 0);
    for (const KeyPlace &k : kKeys) key(k, look, false);
    for (int i = 0; i < kBarKeys; ++i) {
        const Area a = bar_area(i);
        const bool on = i < 3 && look.latched[static_cast<size_t>(i)];
        box(a, kInset, kRadius, on ? Paint{{kLit[0], kLit[1], kLit[2]}, 0.7f, {255, 255, 255}, 0.9f}
                                   : Paint{{34, 40, 54}, 0.42f, {kLine[0], kLine[1], kLine[2]}, 0.45f});
        text(kBarLabels[i], a.x, a.y, 5, on ? kBlack : kWhite, 1);
    }
    const Paint pad{{kGlass[0], kGlass[1], kGlass[2]}, 0.36f, {kLine[0], kLine[1], kLine[2]}, look.touching ? 0.95f : 0.62f};
    box(pad_area(look.pad_right), kInset, 5, pad);
    const Area h = handle_area(look.pad_right);
    box({h.x, h.y, 6, h.h}, 0, 3, look.dragging ? Paint{{kLit[0], kLit[1], kLit[2]}, 0.95f, {255, 255, 255}, 0.9f}
                                                 : Paint{{kLine[0], kLine[1], kLine[2]}, 0.55f, {255, 255, 255}, 0.6f});
}

bool Picture::draw(const Look &look) {
    if (have_ && look == shown_) return false;
    Look plain = look;
    plain.lit.clear();
    if (!have_base_ || !(plain == base_look_)) {
        base(plain);
        base_ = px_, base_look_ = plain, have_base_ = true;
    } else {
        px_ = base_;
    }
    for (const KeyPlace &k : kKeys)
        if (std::find(look.lit.begin(), look.lit.end(), k.vk) != look.lit.end()) key(k, look, true);
    for (int i = 0; i < kBarKeys; ++i)
        if (std::find(look.lit.begin(), look.lit.end(), -1 - i) != look.lit.end()) {
            box(bar_area(i), kInset, kRadius, Paint{{kLit[0], kLit[1], kLit[2]}, 0.85f, {255, 255, 255}, 0.9f});
            text(kBarLabels[i], bar_area(i).x, bar_area(i).y, 5, kBlack, 1);
        }
    shown_ = look, have_ = true;
    return true;
}

}  // namespace desk
