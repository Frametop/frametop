#include "session.h"

#include "layout.h"

#include <algorithm>
#include <cmath>

namespace desk {

namespace {
constexpr int64_t kMs = 1'000'000;
constexpr int64_t kOpenNs = 300 * kMs, kCloseNs = 6000 * kMs, kLitNs = 130 * kMs, kElsewhereNs = 1500 * kMs;
}  // namespace

void Session::open_at(const Board &b, int64_t ns, Out &out) {
    keys.place(b, out.keys);
    touch.reset(), pad.end(), handle_.clear();
    open_ = out.opened = true;
    at_[0] = at_[1] = true, on_pad_ = false;
    away_since_ = ns, saved_height_ = b.origin.y;
    correct.moved();
}

void Session::close(Out &out) {
    if (!open_) return;
    keys.stop(out.keys);
    touch.reset(), pad.end(), handle_.clear(), lit_.clear();
    open_ = false, out.closed = true;
    at_[0] = at_[1] = on_pad_ = false, near_since_ = 0, touch_frames_ = 0;
    if (std::fabs(keys.board().origin.y - saved_height_) > 0.002f) out.placed = keys.board();
}

Session::Out Session::step(const Frame &f, const std::vector<Board> &desks, bool allowed) {
    Out out;
    if (placing_until_) {
        Board b;
        if (flat_.step(f.ns, f.hands, b)) {
            placing_until_ = 0;
            open_at(b, f.ns, out);
            out.placed = b;
        } else if (f.ns > placing_until_) {
            placing_until_ = 0, out.gave_up = true;
        }
        if (placing_until_) return close(out), out;
    }
    if (!allowed) return close(out), out;
    if (!open_) {
        const Board *here = nullptr;
        for (const Board &b : desks)
            if (f.hands[0].seen && f.hands[1].seen && at_desk(b, f.hands[0].pts, false, pad_right) && at_desk(b, f.hands[1].pts, false, pad_right))
                here = &b;
        if (!here) near_since_ = 0;
        else if (!near_since_) near_since_ = f.ns;
        else if (f.ns - near_since_ >= kOpenNs) open_at(*here, f.ns, out);
        if (!open_) return out;
    }
    hands_on_desk(f, out);
    if (!open_) return out;
    use_pad(f, out);
    type(f, out);
    return out;
}

void Session::hands_on_desk(const Frame &f, Out &out) {
    Board b = keys.board();
    const bool dropped = handle_.step(f.ns, f.hands, pad_right, b);
    if (handle_.hand() >= 0 || dropped) {
        keys.place(b, out.keys);
        touch.reset();
        if (dropped) out.placed = b, saved_height_ = b.origin.y;
    }
    for (int h = 0; h < 2; ++h) at_[h] = f.hands[h].seen && (handle_.hand() == h || at_desk(b, f.hands[h].pts, at_[h], pad_right));
    if (at_[0] || at_[1]) {
        if (f.ns - away_since_ > kElsewhereNs) correct.moved();   // the text cursor may be anywhere by now
        away_since_ = f.ns;
    } else if (f.ns - away_since_ > kCloseNs) {
        close(out);
    }
}

void Session::use_pad(const Frame &f, Out &out) {
    const int side = pad_right;
    const Hand &h = f.hands[side];
    const Area area = pad_area(pad_right);
    TouchReader::Touch t;
    const bool read = pad_on && handle_.hand() < 0 && touch.step(h, pad_right, keys.board(), area, t);
    // Pressing Enter, the middle finger is over the pad: that's typing, unless a finger slides on the pad already.
    const bool on = read && over_pad(keys.board(), area, h.pts, on_pad_) && ((on_pad_ && pad.fingers()) || !over_keys(keys.board(), h.pts));
    if (on) pad.step(f.ns, t);
    else if (on_pad_) pad.end();
    on_pad_ = on;
    // The touching finger's height shows where the desk is: taken once it has settled, used when it lifts.
    if (on && pad.fingers()) {
        if (++touch_frames_ == 4) touch_down_ = keys.board().mm(h.pts[t.chance[1] >= t.chance[2] ? kIndexTip : kMiddleTip]).z;
    } else {
        if (touch_frames_ >= 4) keys.touched(touch_down_);
        touch_frames_ = 0;
    }
    out.mouse = pad.take(f.ns);
    if (!out.mouse.left.empty() || out.mouse.right_clicks || out.mouse.middle_clicks) correct.moved();
}

void Session::type(const Frame &f, Out &out) {
    Hand typing[2];
    for (int h = 0; h < 2; ++h) {
        if (!at_[h] || handle_.hand() >= 0) continue;
        if (f.hands[h].confidence > 0) keys.watch(f.ns, h, f.hands[h].pts);
        if (!(on_pad_ && h == static_cast<int>(pad_right))) typing[h] = f.hands[h];
    }
    std::vector<Key> typed;
    if (typing[0].seen || typing[1].seen) keys.step(f.ns, typing, f.head_back, typed);
    else keys.stop(typed);
    if (keys.bar_tapped >= 0 && typing[0].seen + typing[1].seen > 0) light(-1 - keys.bar_tapped, f.ns), ++out.clicks;
    else for (const Key &k : typed) {
        if (k.kind == Key::Up || k.vk == kCtrl || k.vk == kAlt || k.vk == kSuper || k.untype) continue;
        if (k.vk == kCaps) caps_ = !caps_;
        if (keys.sliding()) continue;
        light(k.vk, f.ns);
        if (k.vk == kShift) continue;
        ++out.clicks;
        out.big = out.big || k.vk == kSpace || k.vk == kEnter || k.vk == kBackspace;
    }
    if (correct.loaded()) {
        correct.caps = caps_;
        typed = correct.feed(f.ns, typed);
    }
    out.keys.insert(out.keys.end(), typed.begin(), typed.end());
}

void Session::light(int code, int64_t ns) {
    for (Lit &l : lit_)
        if (l.code == code) return void(l.until = ns + kLitNs);
    lit_.push_back({code, ns + kLitNs});
}

std::vector<int> Session::lit(int64_t ns) const {
    std::vector<int> out;
    for (const Lit &l : lit_)
        if (ns < l.until) out.push_back(l.code);
    auto add = [&](int code) {
        if (code && std::find(out.begin(), out.end(), code) == out.end()) out.push_back(code);
    };
    if (open_ && keys.reader.shift()) add(kShift);
    if (caps_) add(kCaps);
    add(keys.held()), add(keys.sliding());
    std::sort(out.begin(), out.end());
    return out;
}

}  // namespace desk
