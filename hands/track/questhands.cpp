#include "questhands.h"

#include <glob.h>

#include <algorithm>
#include <chrono>
#include <cstdio>

using quest::CropCamera;
using quest::kCrop;
using quest::Mat4;

namespace {

constexpr int64_t kMemGapNs = 200'000'000;     // a hand not run for longer starts its memory over
constexpr int64_t kForgetNs = 2'000'000'000;   // a hand's state is dropped after this long unseen
constexpr int kMinVisible = 11;                // a camera must see this many of the hand's points (UmeFrame's)
constexpr size_t kSizeQuick = 40, kSizeFinal = 500;   // sizing samples: every two-view frame, then every 8th

void put(Tensor &t, const Mat4 &m) {
    float f[16];
    m.to_floats(f);
    t.data.insert(t.data.end(), f, f + 16);
}

}  // namespace

std::string QuestHands::image_runtime() {
    glob_t g{};
    std::string found;
    if (glob("/opt/frametop/venv/lib/python3*/site-packages/sherpa_onnx/lib/libonnxruntime.so", 0, nullptr, &g) == 0 &&
        g.gl_pathc > 0)
        found = g.gl_pathv[g.gl_pathc - 1];
    globfree(&g);
    return found;
}

bool QuestHands::load(const QuestSettings &s, std::string &err) {
    s_ = s;
    if (!OrtModel::open_runtime(s.ort_lib, err)) return false;
    const std::string sfx = s.int8 ? "_int8.onnx" : ".onnx";
    if (!net_[0].load(s.dir + "/fwdpe_1view" + sfx, s.threads, err) ||
        !net_[1].load(s.dir + "/fwdpe_2view" + sfx, s.threads, err) ||
        !scale_net_.load(s.dir + "/fwdpe_scale" + sfx, s.threads, err) ||
        !generic_.load(s.dir + "/hand_model.json", err))
        return false;
    skel_ = generic_;
    existence_ = net_[0].has_output("hand_existence") && net_[1].has_output("hand_existence");
    // memory: Meta's DPE 18x4x4, UmeTrack's 18x6x6
    mem_shape_ = net_[0].input_shape("mem_in");
    if (mem_shape_.size() != 4) {
        err = s.dir + ": fwdpe_1view has no 4-D mem_in input";
        return false;
    }
    mem_shape_[0] = 1;
    mem_size_ = 1;
    for (size_t i = 1; i < mem_shape_.size(); ++i) {
        if (mem_shape_[i] <= 0) {
            err = s.dir + ": fwdpe_1view's mem_in has a dynamic size";
            return false;
        }
        mem_size_ *= size_t(mem_shape_[i]);
    }
    if (scale_net_.output_names().empty()) {
        err = s.dir + ": fwdpe_scale has no output";
        return false;
    }
    return true;
}

bool QuestHands::refine(int id, bool right, V3 pts[21], const std::map<std::string, Image> &images,
                        const std::map<std::string, const Camera *> &cams, int64_t t_ns) {
    const auto t0 = std::chrono::steady_clock::now();
    ++stats.calls;
    for (auto it = state_.begin(); it != state_.end();)
        it = it->first != id && t_ns - it->second.t_ns > kForgetNs ? state_.erase(it) : std::next(it);
    State &st = state_[id];
    if (!st.t_ns || t_ns - st.t_ns > kMemGapNs || st.right != right) st.has_mem = false;
    st.right = right, st.t_ns = t_ns;

    // what the crops must hold: this frame's points, and the skeleton's neutral and open hands at their wrist
    const Mat4 wrist0 = quest::wrist_from_mediapipe(skel_, pts, right);
    std::vector<V3> hold(pts, pts + 21);
    for (const auto &q : {skel_.skin(skel_.neutral(), wrist0), skel_.skin(quest::Angles{}, wrist0)})
        hold.insert(hold.end(), q.begin(), q.end());
    // the two cameras that see the most of the hand, in the cameras' order
    std::vector<std::pair<int, const Camera *>> ranked;
    for (const auto &[name, cam] : cams) {
        if (!images.count(name)) continue;
        const int v = quest::visible_points(*cam, pts, 21);
        if (v >= kMinVisible) ranked.push_back({v, cam});
    }
    std::stable_sort(ranked.begin(), ranked.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
    if (ranked.size() > 2) ranked.resize(2);
    std::vector<const Camera *> used;
    for (const auto &[name, cam] : cams)
        for (const auto &r : ranked)
            if (r.second == cam) used.push_back(cam);
    std::vector<CropCamera> crops;
    std::vector<const Camera *> crop_cams;
    for (const Camera *cam : used) {
        CropCamera c;
        if (!quest::make_crop(*cam, hold.data(), int(hold.size()), right, {0, 1, 0}, s_.focal, c)) continue;
        crops.push_back(c), crop_cams.push_back(cam);
    }
    if (crops.empty()) {
        ++stats.no_crop;
        return false;
    }
    const int V = int(crops.size());

    Tensor img{"images", {1, V, kCrop, kCrop}, std::vector<float>(size_t(V) * kCrop * kCrop)};
    for (int v = 0; v < V; ++v) {
        const Image &im = images.at(crop_cams[size_t(v)]->name);
        quest::warp_crop(*crop_cams[size_t(v)], crops[size_t(v)], im.data, im.width, im.height, im.stride,
                         img.data.data() + size_t(v) * kCrop * kCrop);
    }
    Tensor xf_view{"xf_view", {1, V, 4, 4}, {}}, xf_canon{"xf_canon", {1, 4, 4}, {}},
        mem_in{"mem_in", mem_shape_, {}}, xf_mem{"xf_mem", {1, 4, 4}, {}}, axes{"skel_axes", {1, 22, 3}, {}},
        rest{"skel_rest", {1, 22, 3}, {}};
    std::vector<Mat4> S(crops.size()), E(crops.size());
    for (int v = 0; v < V; ++v)
        S[size_t(v)] = Mat4::scale(1, 1, crops[size_t(v)].f / 200.0), E[size_t(v)] = crops[size_t(v)].world_to_eye;
    if (V == 1) {
        put(xf_view, S[0]);
    } else {
        const Mat4 s0e0 = S[0].inverse() * E[0];
        for (int v = 0; v < V; ++v) put(xf_view, s0e0 * (E[size_t(v)].inverse() * S[size_t(v)]));
        put(xf_canon, S[0]);
    }
    if (st.has_mem && st.mem.size() == mem_size_) {
        mem_in.data = st.mem;
        put(xf_mem, E[0] * st.prev_cam0.inverse());
    } else {
        mem_in.data.assign(mem_size_, 0.0f);
        put(xf_mem, Mat4{});
    }
    for (int j = 0; j < quest::kJoints; ++j) {
        axes.data.insert(axes.data.end(), {float(skel_.axes[j][0]), float(skel_.axes[j][1]), float(skel_.axes[j][2])});
        rest.data.insert(rest.data.end(), {float(skel_.rest[j][0]), float(skel_.rest[j][1]), float(skel_.rest[j][2])});
    }
    if (V == 2 && sizes_.size() < kSizeFinal && (sizes_.size() < kSizeQuick || ++size_calls_ % 8 == 0))
        measure_size(img, xf_view, xf_canon);

    Tensor ja{"joint_angles", {}, {}}, wp{"wrist_pts", {}, {}}, sg{"sigmas", {}, {}}, mo{"mem_out", {}, {}},
        he{"hand_existence", {}, {}};
    std::vector<Tensor *> ins = {&img, &xf_view, &mem_in, &xf_mem, &axes, &rest};
    if (V == 2) ins.push_back(&xf_canon);
    std::vector<Tensor *> outs = {&ja, &wp, &sg, &mo};
    if (existence_) outs.push_back(&he);
    std::string err;
    const bool ran = net_[V - 1].run(ins, outs, err) && ja.data.size() >= 20 && wp.data.size() >= 21 &&
                     mo.data.size() == mem_size_;
    stats.ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    if (!ran) {
        if (err != last_err_) std::fprintf(stderr, "ft-hands: quest model: %s\n", err.empty() ? "short output" : err.c_str());
        last_err_ = err;
        ++stats.errors;
        st.has_mem = false;
        return false;
    }
    quest::Angles angles{};
    for (int j = 0; j < 20; ++j) angles[size_t(j)] = ja.data[size_t(j)];
    V3 wpts[7];
    for (int i = 0; i < 7; ++i) wpts[i] = {wp.data[size_t(i * 3)], wp.data[size_t(i * 3 + 1)], wp.data[size_t(i * 3 + 2)]};
    const Mat4 wrist = E[0].inverse() * quest::procrustes(skel_.wrist_rigid.data(), wpts, 7);
    st.mem = mo.data, st.prev_cam0 = E[0], st.has_mem = true;

    double sigma = 0;
    for (size_t i = 0; i < 21 && i < sg.data.size(); ++i) sigma += sg.data[i] / 21;
    const double existence = existence_ && !he.data.empty() ? he.data[0] : 1.0;
    log_stats(t_ns);
    if (sigma > s_.doubt_sigma || existence < s_.existence_min) {
        ++stats.unsure;
        return false;
    }
    const quest::Points mp = quest::to_mediapipe(skel_.skin(angles, wrist), skel_.thumb_base(wrist));
    double apart = 0;
    for (int i = 0; i < 21; ++i) apart += norm(mp[size_t(i)] - pts[i]) * 1000 / 21;
    stats.apart_mm += apart;
    std::copy(mp.begin(), mp.end(), pts);
    ++stats.used;
    stats.two_view += V == 2;
    return true;
}

// Meta's sizing head on this frame's two-view crops: one sample; the skeleton follows their median.
void QuestHands::measure_size(const Tensor &images, const Tensor &xf_view, const Tensor &xf_canon) {
    Tensor img = images, xv = xf_view, xc = xf_canon, mem{"mem_in", mem_shape_, std::vector<float>(mem_size_, 0.0f)},
           xm{"xf_mem", {1, 4, 4}, {}}, out{scale_net_.output_names()[0], {}, {}};
    put(xm, Mat4{});
    std::string err;
    if (!scale_net_.run({&img, &xv, &xc, &mem, &xm}, {&out}, err) || out.data.empty()) {
        if (err != last_err_) std::fprintf(stderr, "ft-hands: quest sizing model: %s\n", err.c_str());
        last_err_ = err;
        return;
    }
    const double s = out.data[0];
    if (!(s > 0.6 && s < 1.6)) return;
    sizes_.push_back(s);
    std::vector<double> v = sizes_;
    std::nth_element(v.begin(), v.begin() + long(v.size() / 2), v.end());
    scale_ = v[v.size() / 2];
    skel_ = generic_.scaled(scale_);
}

void QuestHands::log_stats(int64_t t_ns) {
    const Stats &last = logged_;
    if (log_ns_ && t_ns - log_ns_ < 10'000'000'000) return;
    if (log_ns_) {
        const int calls = stats.calls - last.calls;
        std::fprintf(stderr,
                     "ft-hands: quest model: %d hand frames, %d used (%d two-view), %d unsure, %d without a crop, "
                     "%d errors, %.1f ms each, %.1f mm from the landmark model's points; hand size x%.3f from %zu samples\n",
                     calls, stats.used - last.used, stats.two_view - last.two_view, stats.unsure - last.unsure,
                     stats.no_crop - last.no_crop, stats.errors - last.errors,
                     calls ? (stats.ms - last.ms) / calls : 0.0,
                     stats.used > last.used ? (stats.apart_mm - last.apart_mm) / (stats.used - last.used) : 0.0, scale_,
                     sizes_.size());
    }
    logged_ = stats, log_ns_ = t_ns;
}

std::unique_ptr<QuestHands> make_quest_hands(const std::string &dir, const std::string &ort, bool int8, int threads) {
    QuestSettings s;
    s.dir = dir, s.ort_lib = ort.empty() ? QuestHands::image_runtime() : ort, s.int8 = int8;
    s.threads = std::clamp(threads, 1, 4);
    auto q = std::make_unique<QuestHands>();
    std::string err;
    if (s.ort_lib.empty()) err = "no ONNX Runtime in the image (HANDS_QUEST_ORT names one)";
    if (!err.empty() || !q->load(s, err)) {
        std::fprintf(stderr, "ft-hands: Quest hand model not used: %s\n", err.c_str());
        return nullptr;
    }
    std::printf("Quest hand model: %s (%s, %d threads), ONNX Runtime %s\n", dir.c_str(), int8 ? "int8" : "float",
                s.threads, s.ort_lib.c_str());
    return q;
}
