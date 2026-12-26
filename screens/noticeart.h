// A notice in the wearer's view (vrnotice.cpp shows it): something Frametop is about to do to them, or has
// done, that a desktop popup on some screen's corner is too easy to miss (user, 2026-12-08, on the camera
// watcher's warning before it resyncs: "Where was I supposed to see the warning? I did not see it."). A
// black pill as dictation's (voicenoticeart.h): an amber disc with "!", a white title and, under it, a grey
// line of detail. Pure pixels and the command's words, no OpenVR.
//   notice SECONDS TITLE[|DETAIL]     shown for SECONDS (0.5 to kMaxSeconds), replacing the one before
//   notice off
#pragma once

#include "fillround.h"
#include "label.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

namespace noticeart {

struct Notice {
    bool off = false;
    double seconds = 0;
    std::string title, detail;
};

struct Art {
    std::vector<uint8_t> px;
    int w = 0, h = 0;
};

constexpr double kMinSeconds = 0.5, kMaxSeconds = 120;
constexpr size_t kMaxTitle = 60, kMaxDetail = 110;   // bytes: longer text is cut, the pill stays in view
constexpr int kTitle = 46, kDetail = 38, kDisc = 76;
constexpr uint8_t kPill[4] = {0, 0, 0, 232}, kAmber[4] = {255, 176, 32, 255};
constexpr uint8_t kWhite[3] = {255, 255, 255}, kGrey[3] = {214, 220, 228}, kBlack[3] = {0, 0, 0};

// Cut to at most `max` bytes, not inside a UTF-8 character, with spaces and newlines trimmed off both ends.
inline std::string Fit(std::string s, size_t max) {
    if (s.size() > max) {
        size_t n = max;
        while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;
        s.resize(n);
    }
    constexpr const char *kSpace = " \t\r\n";
    const size_t a = s.find_first_not_of(kSpace), b = s.find_last_not_of(kSpace);
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

// The command's words after "notice ": false for anything else (no seconds, no title).
inline bool Parse(const char *words, Notice *out) {
    const std::string s = Fit(words ? words : "", 4096);
    Notice n;
    if (s == "off") {
        n.off = true;
        *out = n;
        return true;
    }
    char *end = nullptr;
    const double secs = std::strtod(s.c_str(), &end);
    if (end == s.c_str() || *end != ' ' || !std::isfinite(secs) || secs <= 0) return false;
    const std::string text = end + 1;
    const size_t bar = text.find('|');
    n.seconds = std::clamp(secs, kMinSeconds, kMaxSeconds);
    n.title = Fit(text.substr(0, bar), kMaxTitle);
    n.detail = bar == std::string::npos ? "" : Fit(text.substr(bar + 1), kMaxDetail);
    if (n.title.empty()) return false;
    *out = n;
    return true;
}

inline Art Draw(const Notice &n) {
    using ftvr::FillRound;
    constexpr int padL = 20, gap = 28, padR = 42;
    const bool two = !n.detail.empty();
    const int titleW = label::Width(n.title.c_str(), kTitle), detailW = two ? label::Width(n.detail.c_str(), kDetail) : 0;
    const int textW = std::max(titleW, detailW);
    Art a;
    a.w = padL + kDisc + gap + textW + padR, a.h = two ? 164 : 112;
    a.px.assign(size_t(a.w) * a.h * 4, 0);
    const int W = a.w, H = a.h, cy = H / 2;
    FillRound(a.px, W, H, 0, 0, W, H, std::min(H / 2, 56), kPill);
    FillRound(a.px, W, H, padL, cy - kDisc / 2, padL + kDisc, cy + kDisc / 2, kDisc / 2, kAmber);
    label::Draw(a.px.data(), W, H, "!", 54, padL + kDisc / 2, cy, 255, kBlack);
    const int x = padL + kDisc + gap;
    label::Draw(a.px.data(), W, H, n.title.c_str(), kTitle, x + titleW / 2, two ? cy - 28 : cy, 255, kWhite);
    if (two) label::Draw(a.px.data(), W, H, n.detail.c_str(), kDetail, x + detailW / 2, cy + 30, 255, kGrey);
    return a;
}

}  // namespace noticeart
