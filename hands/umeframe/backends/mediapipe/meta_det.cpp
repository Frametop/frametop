#include "backends/mediapipe/meta_det.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace fht::mediapipe {

namespace {
constexpr int kW = 160, kH = 128, kSlots = 4;

// Oriented input point (0-1) -> source image point (0-1). Each orientation's own inverse is what's needed here.
void to_source(const std::string& o, float u, float v, float& su, float& sv) {
    if (o == "rot180") { su = 1 - u; sv = 1 - v; }
    else if (o == "flip_h") { su = 1 - u; sv = v; }
    else if (o == "flip_v") { su = u; sv = 1 - v; }
    else if (o == "rot90cw") { su = v; sv = 1 - u; }
    else if (o == "rot90ccw") { su = 1 - v; sv = u; }
    else { su = u; sv = v; }
}
bool mirrored(const std::string& o) { return o == "flip_h" || o == "flip_v"; }
bool transposed(const std::string& o) { return o == "rot90cw" || o == "rot90ccw"; }
}  // namespace

bool MetaDetector::load(const std::string& path, int threads, std::string& error) {
    if (!session_.load(path, threads, error)) return false;
    in_ = {"images", {1, kSlots, kH, kW}, std::vector<float>(static_cast<size_t>(kSlots) * kH * kW, 0.0f)};
    xy_ = {"hand_xy", {}, {}};
    size_ = {"hand_size", {}, {}};
    score_ = {"hand_score", {}, {}};
    loaded_ = true;
    return true;
}

MetaDetector::Feed MetaDetector::feed_for(const std::string& camera) {
    // From dev/det_order_search.py on a Frame recording (2026-11-21), each camera alone:
    //   slam_left slot 0 rot180 (89% found), slam_right slot 2 as is (64%), upper_left slot 0 flip_h (43%).
    // Directions: the ones the landmark model confirmed most often on that recording.
    if (camera == "slam_left") return {0, "rot180", {180, 90, 135, 225}};
    if (camera == "slam_right") return {2, "none", {180, 225, 135, 270}};
    if (camera == "upper_left") return {0, "flip_h", {135, 90, 180, 45}};
    if (camera == "upper_right") return {0, "flip_h", {225, 270, 180, 315}};  // untested (doesn't reach the tracker yet)
    return {0, "none", {180, 90, 270, 0}};
}

namespace {
// Average hand on the recording (tools/fht_mp_score with TEMPLATE=1): upright (wrist below, fingers up), index
// knuckle on the image's left. Image points in "hand scale" units around the wrist/middle-knuckle midpoint; metric
// points as MediaPipe's world landmarks (image axes).
constexpr float kTplPx[42] = {-0.000f, 0.726f, -0.538f, 0.365f, -0.831f, -0.147f, -0.964f, -0.586f, -1.112f, -0.881f, -0.367f, -0.721f, -0.405f, -1.320f, -0.410f, -1.635f, -0.393f, -1.863f, -0.000f, -0.726f, 0.063f, -1.365f, 0.099f, -1.678f, 0.142f, -1.898f, 0.310f, -0.621f, 0.415f, -1.191f, 0.448f, -1.490f, 0.478f, -1.706f, 0.570f, -0.436f, 0.725f, -0.832f, 0.784f, -1.051f, 0.825f, -1.219f};
constexpr float kTplWorld[63] = {-0.0015f, 0.0706f, 0.0225f, -0.0249f, 0.0457f, 0.0151f, -0.0369f, 0.0257f, 0.0101f, -0.0458f, 0.0041f, 0.0001f, -0.0532f, -0.0128f, -0.0050f, -0.0157f, -0.0052f, -0.0025f, -0.0180f, -0.0269f, -0.0028f, -0.0197f, -0.0432f, -0.0025f, -0.0206f, -0.0550f, -0.0054f, -0.0017f, -0.0033f, -0.0017f, 0.0014f, -0.0265f, 0.0023f, 0.0031f, -0.0466f, 0.0028f, 0.0046f, -0.0576f, -0.0012f, 0.0104f, 0.0024f, 0.0018f, 0.0163f, -0.0193f, 0.0036f, 0.0190f, -0.0364f, 0.0018f, 0.0198f, -0.0482f, 0.0021f, 0.0214f, 0.0127f, 0.0051f, 0.0300f, -0.0036f, 0.0047f, 0.0351f, -0.0163f, 0.0017f, 0.0368f, -0.0234f, -0.0018f};
// Meta's box center sits this far from that midpoint (hand scale units, upright axes), and its raw size is this many
// hand scales. (MetaDetector::find returns 1.8x the raw size.)
constexpr float kBoxOffX = 0.022f, kBoxOffY = 0.450f, kRawPerScale = 2.5f;
}  // namespace

HandLandmarks guess_hand(float cx, float cy, float box_size, float deg, bool right) {
    HandLandmarks lm;
    float scale = box_size / (1.8f * kRawPerScale);
    float a = deg * 0.01745329f, c = std::cos(a), s = std::sin(a);
    float mx = right ? -1.0f : 1.0f;  // the template is a left palm (or right back) facing the camera
    auto turn = [&](float x, float y, float& ox, float& oy) { ox = c * x - s * y; oy = s * x + c * y; };
    float dx, dy;
    turn(mx * kBoxOffX * scale, kBoxOffY * scale, dx, dy);
    float ox = cx - dx, oy = cy - dy;
    for (int j = 0; j < kLandmarks; ++j) {
        turn(mx * kTplPx[2 * j] * scale, kTplPx[2 * j + 1] * scale, dx, dy);
        lm.px[2 * j] = ox + dx;
        lm.px[2 * j + 1] = oy + dy;
        float wx, wy;
        turn(mx * kTplWorld[3 * j], kTplWorld[3 * j + 1], wx, wy);
        lm.world[j] = {wx, wy, kTplWorld[3 * j + 2]};
    }
    lm.right_score = right ? 1.0f : 0.0f;
    lm.valid = true;
    return lm;
}

std::vector<MetaDetector::Found> MetaDetector::find(const Image& img, const Feed& f, float min_score) {
    auto r = find_multi({View{&img, f}}, min_score);
    return r.empty() ? std::vector<Found>{} : r[0];
}

std::vector<std::vector<MetaDetector::Found>> MetaDetector::find_multi(const std::vector<View>& views, float min_score) {
    std::vector<std::vector<Found>> out(views.size());
    if (!loaded_) return out;
    auto t0 = std::chrono::steady_clock::now();
    std::fill(in_.data.begin(), in_.data.end(), 0.0f);
    std::vector<int> slot_of(views.size(), -1);
    bool used[kSlots] = {};
    for (size_t n = 0; n < views.size(); ++n) {
        const Image& img = *views[n].img;
        const Feed& f = views[n].feed;
        int slot = std::clamp(f.slot, 0, kSlots - 1);
        if (img.width <= 0 || img.height <= 0 || used[slot]) continue;
        used[slot] = true;
        slot_of[n] = slot;
        float* dst = in_.data.data() + static_cast<size_t>(slot) * kH * kW;
        // Area-average the oriented image into 160x128 (4x4 samples per input pixel), 0-1.
        constexpr int k = 4;
        for (int y = 0; y < kH; ++y)
            for (int x = 0; x < kW; ++x) {
                int sum = 0;
                for (int j = 0; j < k; ++j)
                    for (int i = 0; i < k; ++i) {
                        float u = (x + (i + 0.5f) / k) / kW, v = (y + (j + 0.5f) / k) / kH, su, sv;
                        to_source(f.orient, u, v, su, sv);
                        int px = std::clamp(static_cast<int>(su * img.width), 0, img.width - 1);
                        int py = std::clamp(static_cast<int>(sv * img.height), 0, img.height - 1);
                        sum += img.data[static_cast<size_t>(py) * img.stride + px];
                    }
                dst[y * kW + x] = sum / (k * k * 255.0f);
            }
    }
    std::vector<Tensor*> outs = {&xy_, &size_, &score_};
    std::string err;
    if (!session_.run({&in_}, outs, err)) return out;
    for (size_t n = 0; n < views.size(); ++n) {
        int slot = slot_of[n];
        if (slot < 0) continue;
        const Image& img = *views[n].img;
        const Feed& f = views[n].feed;
        float span = static_cast<float>(transposed(f.orient) ? img.height : img.width);  // oriented width, source px
        for (int side = 0; side < 2; ++side) {
            float sc = score_.data[slot * 2 + side];
            if (sc < min_score) continue;
            float u = xy_.data[(slot * 2 + side) * 2], v = xy_.data[(slot * 2 + side) * 2 + 1], su, sv;
            to_source(f.orient, u, v, su, sv);
            Found h;
            h.score = sc;
            h.cx = su * img.width;
            h.cy = sv * img.height;
            // Crop side: the landmark model confirmed most finds with a crop ~1.8x the detector's size (recording sweep).
            h.size = std::clamp(1.8f * size_.data[slot * 2 + side], 0.08f, 0.5f) * span;
            h.right = (side == 1) != mirrored(f.orient);
            out[n].push_back(h);
        }
    }
    last_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return out;
}

}  // namespace fht::mediapipe
