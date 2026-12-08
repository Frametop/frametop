#include "backends/mediapipe/mp_hands.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace fht::mediapipe {

namespace {

constexpr int kDetSize = 192, kLmSize = 224, kAnchors = 2016;
constexpr float kPi = 3.14159265358979f;

float wrap_angle(float a) {
    a = std::fmod(a + kPi, 2 * kPi);
    if (a < 0) a += 2 * kPi;
    return a - kPi;
}

// Fills an RGB float tensor (NHWC) by sampling the image through a 2x3 affine map (output pixel -> image pixel),
// bilinear, zero outside.
void warp_to_tensor(const Image& img, const float M[6], int size, float* out) {
    for (int v = 0; v < size; ++v)
        for (int u = 0; u < size; ++u) {
            float x = M[0] * u + M[1] * v + M[2], y = M[3] * u + M[4] * v + M[5];
            float val = 0;
            if (x >= 0 && y >= 0 && x <= img.width - 1 && y <= img.height - 1) {
                int x0 = static_cast<int>(x), y0 = static_cast<int>(y);
                int x1 = std::min(x0 + 1, img.width - 1), y1 = std::min(y0 + 1, img.height - 1);
                float fx = x - x0, fy = y - y0;
                const uint8_t* r0 = img.data + static_cast<size_t>(y0) * img.stride;
                const uint8_t* r1 = img.data + static_cast<size_t>(y1) * img.stride;
                float a = r0[x0] + (r0[x1] - r0[x0]) * fx, b = r1[x0] + (r1[x1] - r1[x0]) * fx;
                val = (a + (b - a) * fy) * (1.0f / 255.0f);
            }
            float* p = out + (static_cast<size_t>(v) * size + u) * 3;
            p[0] = p[1] = p[2] = val;
        }
}

double ms_since(std::chrono::steady_clock::time_point t) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
}

}  // namespace

bool HandModels::load(const std::string& dir, bool lite, int threads, std::string& error) {
    if (!detector_.load(dir + (lite ? "/palm_detection_lite.onnx" : "/hand_detector.onnx"), threads, error)) return false;
    if (!landmarker_.load(dir + (lite ? "/hand_landmark_lite.onnx" : "/hand_landmarks_detector.onnx"), threads, error))
        return false;
    det_in_ = {"input_1", {1, kDetSize, kDetSize, 3}, std::vector<float>(kDetSize * kDetSize * 3)};
    det_out_[0].name = "Identity";
    det_out_[1].name = "Identity_1";
    for (auto& in : lm_in_) in = {"input_1", {1, kLmSize, kLmSize, 3}, std::vector<float>(kLmSize * kLmSize * 3)};
    const char* names[4] = {"Identity", "Identity_1", "Identity_2", "Identity_3"};
    for (auto& outs : lm_out_)
        for (int i = 0; i < 4; ++i) outs[i].name = names[i];
    // SSD anchors (palm_detection_full): layers with strides 8,16,16,16, 2 anchors each, grouped by stride.
    const int strides[4] = {8, 16, 16, 16};
    for (int layer = 0; layer < 4;) {
        int last = layer, per_cell = 0;
        while (last < 4 && strides[last] == strides[layer]) {
            per_cell += 2;
            ++last;
        }
        int fm = (kDetSize + strides[layer] - 1) / strides[layer];
        for (int y = 0; y < fm; ++y)
            for (int x = 0; x < fm; ++x)
                for (int k = 0; k < per_cell; ++k) anchors_.push_back({(x + 0.5f) / fm, (y + 0.5f) / fm});
        layer = last;
    }
    if (static_cast<int>(anchors_.size()) != kAnchors) {
        error = "anchor count mismatch";
        return false;
    }
    return true;
}

std::vector<Palm> HandModels::detect_palms(const Image& img, int quarter_turns, float min_score, const Region* region) {
    auto t0 = std::chrono::steady_clock::now();
    // Letterbox the (turned) image, or a square region of it, into 192x192. Detector pixel (u, v) -> image pixel via M.
    float s = static_cast<float>(kDetSize) / (region ? region->side : std::max(img.width, img.height));
    float a = quarter_turns * kPi / 2, c = std::cos(a), sn = std::sin(a);
    float icx = region ? region->cx : img.width / 2.0f, icy = region ? region->cy : img.height / 2.0f, half = kDetSize / 2.0f;
    // image = center + R(a) * ((u - half) / s, (v - half) / s)
    float M[6] = {c / s, -sn / s, icx - (c * half - sn * half) / s, sn / s, c / s, icy - (sn * half + c * half) / s};
    warp_to_tensor(img, M, kDetSize, det_in_.data.data());
    std::vector<Tensor*> outs = {&det_out_[0], &det_out_[1]};
    std::string err;
    std::vector<Palm> found;
    if (!detector_.run({&det_in_}, outs, err)) return found;
    const float* raw = det_out_[0].data.data();
    const float* sc = det_out_[1].data.data();
    auto map = [&](float nx, float ny, float& x, float& y) {  // normalized detector coords -> image pixels
        float u = nx * kDetSize, v = ny * kDetSize;
        x = M[0] * u + M[1] * v + M[2];
        y = M[3] * u + M[4] * v + M[5];
    };
    for (int i = 0; i < kAnchors; ++i) {
        float score = 1.0f / (1.0f + std::exp(-std::clamp(sc[i], -100.0f, 100.0f)));
        if (score < min_score) continue;
        const float* r = raw + static_cast<size_t>(i) * 18;
        Palm p;
        p.score = score;
        float ax = anchors_[i][0], ay = anchors_[i][1];
        map(r[0] / kDetSize + ax, r[1] / kDetSize + ay, p.cx, p.cy);
        p.w = r[2] / s;  // box size in image pixels (turns by 90 degrees keep it axis-aligned)
        p.h = r[3] / s;
        if (quarter_turns % 2) std::swap(p.w, p.h);
        for (int k = 0; k < 7; ++k) map(r[4 + 2 * k] / kDetSize + ax, r[5 + 2 * k] / kDetSize + ay, p.keypoints[2 * k], p.keypoints[2 * k + 1]);
        found.push_back(p);
    }
    // Non-maximum suppression (MediaPipe uses weighted NMS; plain NMS is enough to pick hands).
    std::sort(found.begin(), found.end(), [](const Palm& x, const Palm& y) { return x.score > y.score; });
    std::vector<Palm> keep;
    for (auto& p : found) {
        bool overlaps = false;
        for (auto& k : keep) overlaps |= box_iou(p, k) > 0.3f;
        if (!overlaps) keep.push_back(p);
    }
    last_detect_ms = static_cast<float>(ms_since(t0));
    return keep;
}

HandLandmarks HandModels::landmarks(const Image& img, const HandRect& r, int slot) {
    slot = slot ? 1 : 0;
    Tensor& lm_in = lm_in_[slot];
    Tensor* lm_out = lm_out_[slot];
    auto t0 = std::chrono::steady_clock::now();
    HandLandmarks out;
    float c = std::cos(r.rotation), s = std::sin(r.rotation), k = r.size / kLmSize, half = kLmSize / 2.0f;
    float M[6] = {c * k, -s * k, r.cx - (c * half - s * half) * k, s * k, c * k, r.cy - (s * half + c * half) * k};
    warp_to_tensor(img, M, kLmSize, lm_in.data.data());
    std::vector<Tensor*> outs = {&lm_out[0], &lm_out[1], &lm_out[2], &lm_out[3]};
    std::string err;
    if (!landmarker_.run({&lm_in}, outs, err) || lm_out[0].data.size() < 63 || lm_out[3].data.size() < 63) return out;
    out.presence = lm_out[1].data[0];
    out.right_score = lm_out[2].data[0];
    for (int j = 0; j < kLandmarks; ++j) {
        float u = lm_out[0].data[3 * j], v = lm_out[0].data[3 * j + 1];
        out.px[2 * j] = M[0] * u + M[1] * v + M[2];
        out.px[2 * j + 1] = M[3] * u + M[4] * v + M[5];
        out.rel_z[j] = lm_out[0].data[3 * j + 2] * k;
        // World landmarks come in crop axes: turn them back into image axes.
        float wx = lm_out[3].data[3 * j], wy = lm_out[3].data[3 * j + 1], wz = lm_out[3].data[3 * j + 2];
        out.world[j] = {c * wx - s * wy, s * wx + c * wy, wz};
    }
    out.valid = true;
    slot_ms[slot] = static_cast<float>(ms_since(t0));
    last_landmark_ms = slot_ms[slot];
    return out;
}

HandRect rect_from_palm(const Palm& p) {
    float x0 = p.keypoints[0], y0 = p.keypoints[1], x2 = p.keypoints[4], y2 = p.keypoints[5];
    HandRect r;
    r.rotation = wrap_angle(kPi / 2 - std::atan2(-(y2 - y0), x2 - x0));
    float c = std::cos(r.rotation), s = std::sin(r.rotation);
    const float shift_y = -0.5f;  // towards the fingers
    r.cx = p.cx - p.h * shift_y * s;
    r.cy = p.cy + p.h * shift_y * c;
    r.size = std::max(p.w, p.h) * 2.6f;
    return r;
}

HandRect rect_from_landmarks(const HandLandmarks& lm) {
    // Rotation: wrist -> middle-finger base. Box: landmarks' extent in the turned frame, center shifted, x2.
    float x0 = lm.px[0], y0 = lm.px[1], x1 = lm.px[18], y1 = lm.px[19];
    HandRect r;
    r.rotation = wrap_angle(kPi / 2 - std::atan2(-(y1 - y0), x1 - x0));
    float c = std::cos(r.rotation), s = std::sin(r.rotation);
    float minu = 1e9f, maxu = -1e9f, minv = 1e9f, maxv = -1e9f;
    for (int j = 0; j < kLandmarks; ++j) {
        float dx = lm.px[2 * j] - x0, dy = lm.px[2 * j + 1] - y0;
        float u = c * dx + s * dy, v = -s * dx + c * dy;  // into the hand's frame
        minu = std::min(minu, u); maxu = std::max(maxu, u);
        minv = std::min(minv, v); maxv = std::max(maxv, v);
    }
    float mu = (minu + maxu) / 2, mv = (minv + maxv) / 2, w = maxu - minu, h = maxv - minv;
    const float shift_y = -0.1f;
    mv += h * shift_y;
    r.cx = x0 + c * mu - s * mv;
    r.cy = y0 + s * mu + c * mv;
    r.size = std::max(w, h) * 2.0f;
    return r;
}

float box_iou(const Palm& a, const Palm& b) {
    float ix = std::max(0.0f, std::min(a.cx + a.w / 2, b.cx + b.w / 2) - std::max(a.cx - a.w / 2, b.cx - b.w / 2));
    float iy = std::max(0.0f, std::min(a.cy + a.h / 2, b.cy + b.h / 2) - std::max(a.cy - a.h / 2, b.cy - b.h / 2));
    float inter = ix * iy, uni = a.w * a.h + b.w * b.h - inter;
    return uni > 0 ? inter / uni : 0;
}

}  // namespace fht::mediapipe
