#include "keyboard.h"

#include "layout.h"

#include <algorithm>
#include <cmath>

namespace desk {

void Keyboard::place(const Board &b, std::vector<Key> &out) {
    stop(out);
    board_ = b;
    height_.reset();
    reader.placed();
}

void Keyboard::stop(std::vector<Key> &out) {
    holds_.release(out);
    reader.reset(out);
    slide_.clear(), bar_.clear(), fingers_.clear();
}

bool Keyboard::lower(float down) {
    if (down == 0) return false;
    board_.lower(down);
    fingers_.lowered(down), holds_.lowered(down), slide_.lowered(down), height_.moved(down);
    return true;
}

bool Keyboard::step(int64_t ns, const Hand hands[2], Vec3 head_back, std::vector<Key> &out) {
    if (!board_.valid) return false;
    bar_tapped = -1;
    fingers_.step(ns, hands, board_);
    holds_.step(ns, fingers_, out);
    if (const int i = bar_.step(ns, fingers_); i >= 0) bar_.tap(bar_tapped = i, out);
    const int was = slide_.sliding();
    std::vector<Key> slid;
    slide_.step(ns, fingers_, reader.shift(), slid);
    if (slide_.sliding() && !was) holds_.release(out);   // a Backspace held down lets go before the slide highlights
    out.insert(out.end(), slid.begin(), slid.end());

    std::vector<Key> typed;
    reader.step(ns, hands, board_, head_back, typed);
    if (bar_.busy(ns, fingers_))   // a tap on the row, not on the number key below it
        typed.erase(std::remove_if(typed.begin(), typed.end(), [](const Key &k) { return k.kind == Key::Tap; }), typed.end());
    float down = 0;
    for (const Key &k : typed)
        if (Vec3 at; k.kind == Key::Tap && fingers_.pressed(ns, k.vk, at) >= 0)
            if (const float d = height_.pressed(at.z); d != 0) down = d;
    caps_.step(ns, fingers_, reader.shift(), typed, 0);
    slide_.filter(ns, fingers_, typed, 0);
    std::vector<Key> keys;
    for (const Key &k : typed) {
        if (k.kind != Key::Tap) {
            keys.push_back(k);
            continue;
        }
        slide_.typed(ns, k.vk, fingers_);
        holds_.typed(ns, k, fingers_, keys);
    }
    bar_.apply(keys);
    out.insert(out.end(), keys.begin(), keys.end());
    return lower(down);
}

bool at_desk(const Board &b, const HandPoints &p, bool was, bool pad_right) {
    if (!b.valid) return false;
    const Vec3 at = b.mm((p[1] + p[2] + p[3] + p[4]) * 0.25f);
    const float slack = was ? 30 : 0, pad = pad_area(pad_right).x, out = std::fabs(pad) + pad_area(pad_right).w / 2;
    const float left = pad_right ? kKeysLeft - 20 : -out, right = pad_right ? out : kKeysRight + 20;
    return at.x >= left - slack && at.x <= right + slack && std::fabs(at.y) <= 110 + slack && at.z >= -60 - slack && at.z <= 60;
}

bool over_keys(const Board &b, const HandPoints &p) {
    if (!b.valid) return false;
    const Vec3 index = b.mm(p[kIndexTip]), middle = b.mm(p[kMiddleTip]), at = middle.z > index.z + 5 ? middle : index;
    for (const KeyPlace &k : kKeys)
        if (outside(k.at, at.x, at.y) <= 0) return true;
    return false;
}

}  // namespace desk
