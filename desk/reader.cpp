#include "reader.h"

#include "layout.h"

#include <algorithm>
#include <cmath>

namespace desk {

namespace {
constexpr int64_t kIdleNs = 1'000'000'000;   // no hand on the keyboard this long: the model starts afresh
constexpr float kShiftOn = 0.4f, kShiftOff = 0.1f;

void softmax(const float *in, int n, float *out) {
    const float top = *std::max_element(in, in + n);
    float sum = 0;
    for (int i = 0; i < n; ++i) sum += out[i] = std::exp(in[i] - top);
    for (int i = 0; i < n; ++i) out[i] /= sum;
}
bool in_box(Vec3 p) { return std::fabs(p.x) < 250 && std::fabs(p.y) < 150 && p.z > -150 && p.z < 50; }
}  // namespace

const std::array<int, KeyReader::kSymbols> &KeyReader::alphabet() {
    static const std::array<int, kSymbols> a = {0,   32,  65,  66,  67,  68,  69,  70,  71,  72,  73,  74,  75,  76,  77,
                                                78,  79,  80,  81,  82,  83,  84,  85,  86,  87,  88,  89,  90,  8,   13,
                                                9,   49,  50,  51,  52,  53,  54,  55,  56,  57,  48,  186, 187, 188, 189,
                                                190, 191, 192, 219, 220, 221, 222, 27,  37,  38,  39,  40};
    return a;
}

bool KeyReader::features(const Board &b, const Hand &h, bool right, float tilt, float out[kPerHand]) {
    std::fill_n(out, kPerHand, 0.0f);
    if (!h.seen) return false;
    const Vec3 index = b.mm(h.pts[kIndexTip]);
    bool on = h.confidence > 0.5f && index.y <= 70 && (right ? index.x <= 250 : index.x >= -160);
    // Meta's featurizer gives each finger four points and then fills all four with its tip; from the first finger
    // outside the keyboard's box on, zeros.
    for (int d = 0; d < kDigits; ++d) {
        const Vec3 p = b.mm(h.pts[static_cast<size_t>(d)]);
        on = on && in_box(p);
        for (int slot = 0; on && slot < 4; ++slot) {
            float *o = out + 2 + d * 12 + slot * 3;
            o[0] = right ? -p.x : p.x, o[1] = p.y, o[2] = p.z;
        }
    }
    if (on) out[0] = h.confidence, out[1] = tilt;
    return on;
}

void KeyReader::reset(std::vector<Key> &out) {
    if (shift_) out.push_back({Key::Up, kShift});
    shift_ = false, symbol_ = 0;
    counts_[0] = counts_[1] = false;
    if (!fresh_) st_ = State{};
    fresh_ = true;
}

void KeyReader::step(int64_t ns, const Hand hands[2], const Board &b, Vec3 head_back, std::vector<Key> &out) {
    if (!model_ || !b.valid) return;
    if (!fresh_ && ns - active_ > kIdleNs) reset(out);
    const float pitch = std::acos(std::clamp(-dot(head_back, b.y), -1.0f, 1.0f));
    if (!have_pitch_) pitch0_ = pitch, have_pitch_ = true;
    float feat[2 * kPerHand], lat[2 * kFeatures] = {};
    for (int k = 0; k < 2; ++k) {
        counts_[k] = features(b, hands[k], k == 1, pitch - pitch0_, feat + k * kPerHand);
        if (counts_[k]) std::copy(hands[k].features.begin(), hands[k].features.end(), lat + k * kFeatures);
    }
    if (counts_[0] || counts_[1]) active_ = ns;
    else if (fresh_) return;
    float o[kOutputs];
    if (!model_(feat, lat, o, st_)) return;
    fresh_ = false;
    decode(o, out);
}

// Meta's greedy decoder: the best key wins against "none" on a tie, and is typed when the winner changes to it.
void KeyReader::decode(const float o[kOutputs], std::vector<Key> &keys) {
    float p[kSymbols], s[2];
    softmax(o, kSymbols, p);
    softmax(o + kSymbols, 2, s);   // Shift's; Alt's come after it, and Meta blocks Alt
    if (const bool now = shift_ ? s[1] >= kShiftOff : s[1] > kShiftOn; now != shift_) {
        shift_ = now;
        keys.push_back({now ? Key::Down : Key::Up, kShift});
    }
    const int best = static_cast<int>(std::max_element(p + 1, p + kSymbols) - p), symbol = p[best] >= p[0] ? best : 0;
    if (symbol == symbol_) return;
    symbol_ = symbol;
    if (!symbol) return;
    Key key{Key::Tap, alphabet()[static_cast<size_t>(symbol)], shift_};
    for (int i = 1; i < kSymbols; ++i) {
        const int vk = alphabet()[static_cast<size_t>(i)];
        if (vk >= 'A' && vk <= 'Z') key.odds[static_cast<size_t>(vk - 'A')] = p[i];
        else if (vk == kQuote) key.odds[26] = p[i];
    }
    keys.push_back(key);
}

}  // namespace desk
