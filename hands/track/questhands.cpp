#include "questhands.h"
#include "npuclient.h"
#include "questfeatures.h"
#include "tracker.h"

#include <glob.h>
#include <limits.h>
#include <stdlib.h>
#include <sys/stat.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <system_error>
#include <thread>

using quest::CropCamera;
using quest::kCrop;
using quest::Mat4;

namespace {

constexpr int64_t kMemGapNs = 200'000'000;     // a hand not run for longer starts its memory over
constexpr int64_t kForgetNs = 2'000'000'000;   // a hand's state is dropped after this long unseen
constexpr int kMinVisible = 11;                // a camera must see this many of the hand's points (UmeFrame's)
constexpr size_t kSizeQuick = 40, kSizeFinal = 500;   // sizing samples: every two-view frame, then every 8th
// the heads' input: the backbone's output in Meta's graph (hands/quest/convert.py's FEATURES), one row a view
const char *const kFeatures = "/d/qe/Conv_28_output_0";

void put(Tensor &t, const Mat4 &m) {
    float f[16];
    m.to_floats(f);
    t.data.insert(t.data.end(), f, f + 16);
}

bool exists(const std::string &path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0;
}

double ms_since(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

std::string last_match(const std::string &pattern) {
    glob_t g{};
    std::string found;
    if (glob(pattern.c_str(), 0, nullptr, &g) == 0 && g.gl_pathc > 0) found = g.gl_pathv[g.gl_pathc - 1];
    globfree(&g);
    return found;
}

}  // namespace

std::string QuestHands::image_runtime() {
    return last_match("/opt/frametop/venv/lib/python3*/site-packages/sherpa_onnx/lib/libonnxruntime.so");
}

std::string QuestHands::source_runtime(const std::string &exe) {
    char real[PATH_MAX];
    if (!realpath(exe.c_str(), real)) return "";
    const std::string tail = "/hands/build/ft-hands", path = real;
    if (path.size() <= tail.size() || path.compare(path.size() - tail.size(), tail.size(), tail) != 0) return "";
    return last_match(path.substr(0, path.size() - tail.size()) +
                      "/voice/build/venv/lib/python3*/site-packages/sherpa_onnx/lib/libonnxruntime.so");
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
    update_skel_cache();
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
    // The heads, for the backbone on the NPU: hands/quest/convert.py's, with the id of the backbone they were cut
    // from. One thread each: a head is a few small layers, and a thread pool's wake-ups cost more than they save.
    const std::string id = s.dir + "/quest_backbone.id";
    if (exists(id) || exists(s.dir + "/fwdpe_2view_head.onnx")) {
        std::string e;
        heads_ = read_backbone_id(id, backbone_id_) && head_[0].load(s.dir + "/fwdpe_1view_head.onnx", 1, e) &&
                 head_[1].load(s.dir + "/fwdpe_2view_head.onnx", 1, e) &&
                 scale_head_.load(s.dir + "/fwdpe_scale_head.onnx", 1, e) &&
                 head_[0].input_shape(kFeatures).size() == 4 && head_[1].input_shape(kFeatures).size() == 4;
        if (!heads_)
            std::fprintf(stderr, "ft-hands: quest model: its backbone runs on the CPU only: %s\n",
                         e.empty() ? "the heads or quest_backbone.id don't match (run hands/quest/convert.py again)"
                                   : e.c_str());
    }
    return true;
}

void QuestHands::update_skel_cache() {
    neutral_rest_ = skel_.skin(skel_.neutral(), Mat4{});
    open_rest_ = skel_.skin(quest::Angles{}, Mat4{});
    axes_tensor_.data.clear();
    rest_tensor_.data.clear();
    axes_tensor_.data.reserve(quest::kJoints * 3);
    rest_tensor_.data.reserve(quest::kJoints * 3);
    for (int j = 0; j < quest::kJoints; ++j) {
        axes_tensor_.data.insert(axes_tensor_.data.end(), {float(skel_.axes[j][0]), float(skel_.axes[j][1]), float(skel_.axes[j][2])});
        rest_tensor_.data.insert(rest_tensor_.data.end(), {float(skel_.rest[j][0]), float(skel_.rest[j][1]), float(skel_.rest[j][2])});
    }
}

bool QuestHands::holds(int id, int64_t t_ns) const {
    const auto it = state_.find(id);
    return it != state_.end() && it->second.sure && it->second.has_mem && t_ns - it->second.t_ns <= kMemGapNs;
}

double QuestHands::doubt(int id) const {
    const auto it = state_.find(id);
    return it != state_.end() ? it->second.doubt : 0;
}

void QuestHands::run(std::vector<Hand> &hands, const std::map<std::string, Image> &images,
                     const std::map<std::string, const Camera *> &cams, int64_t t_ns) {
    const auto t0 = std::chrono::steady_clock::now();
    for (auto it = state_.begin(); it != state_.end();)
        it = t_ns - it->second.t_ns > kForgetNs ? state_.erase(it) : std::next(it);
    std::vector<Job> jobs;
    for (Hand &h : hands) {
        h.sure = h.exists = h.smoothed = false;
        ++stats.calls;
        Job job;
        if (prepare(h, images, cams, t_ns, job)) jobs.push_back(std::move(job));
    }
    if (features_ && heads_ && !jobs.empty() && features_->ready()) backbone_on_npu(jobs, images);
    for (Job &job : jobs) {
        if (job.features) continue;
        stats.cpu_views += job.V();
        job.views = {"images", {1, job.V(), kCrop, kCrop}, std::vector<float>(size_t(job.V()) * kCrop * kCrop)};
        for (int v = 0; v < job.V(); ++v) {
            const Image &im = images.at(job.cams[size_t(v)]->name);
            quest::warp_crop(*job.cams[size_t(v)], job.crops[size_t(v)], im.data, im.width, im.height, im.stride,
                             job.views.data.data() + size_t(v) * kCrop * kCrop);
        }
    }
    infer(jobs);
    for (Job &job : jobs) finish(job, t_ns);
    stats.ms += ms_since(t0);
    log_stats(t_ns);
}

// Every job's views through ft-npud, a request at a time of up to NpuClient::kMaxCrops views (a hand's views in
// one request); after a failed request the jobs left run on the CPU.
void QuestHands::backbone_on_npu(std::vector<Job> &jobs, const std::map<std::string, Image> &images) {
    for (size_t j = 0; j < jobs.size();) {
        size_t k = j;
        int n = 0;
        const auto t0 = std::chrono::steady_clock::now();
        while (k < jobs.size() && n + jobs[k].V() <= NpuClient::kMaxCrops) {
            for (int v = 0; v < jobs[k].V(); ++v) {
                const Image &im = images.at(jobs[k].cams[size_t(v)]->name);
                quest::warp_crop(*jobs[k].cams[size_t(v)], jobs[k].crops[size_t(v)], im.data, im.width, im.height,
                                 im.stride, features_->crop(n + v));
            }
            n += jobs[k].V(), ++k;
        }
        if (k == j || !features_->run(n, ms_since(t0))) return;
        for (int at = 0; j < k; ++j) {
            Job &job = jobs[j];
            job.views = {kFeatures, {job.V(), QuestFeatures::kC, QuestFeatures::kH, QuestFeatures::kW}, {}};
            job.views.data.reserve(size_t(job.V()) * QuestFeatures::kFloats);
            for (int v = 0; v < job.V(); ++v, ++at)
                job.views.data.insert(job.views.data.end(), features_->features(at),
                                      features_->features(at) + QuestFeatures::kFloats);
            job.features = true;
            stats.npu_views += job.V();
        }
    }
}

bool QuestHands::prepare(Hand &hand, const std::map<std::string, Image> &images,
                         const std::map<std::string, const Camera *> &cams, int64_t t_ns, Job &job) {
    State &st = state_[hand.id];
    if (!st.t_ns || t_ns - st.t_ns > kMemGapNs || st.right != hand.right) st.has_mem = false;
    job.held = st.has_mem && st.sure;
    st.right = hand.right, st.t_ns = t_ns, st.sure = false;
    const V3 *pts = hand.pts;

    // what the crops must hold: the points, and the skeleton's neutral and open hands at their wrist
    // (cached in rest space and rigidly transformed by wrist0 — identical to skel_.skin(..., wrist0))
    const V3 src[5] = {open_rest_[5], open_rest_[8], open_rest_[11], open_rest_[14], open_rest_[17]};
    V3 dst[5] = {pts[0], pts[5], pts[9], pts[13], pts[17]};
    Mat4 wrist0;
    if (!hand.right) {
        wrist0 = quest::procrustes(src, dst, 5);
    } else {
        for (V3 &p : dst) p[0] = -p[0];
        wrist0 = Mat4::scale(-1, 1, 1) * quest::procrustes(src, dst, 5);
    }
    V3 hold[63];
    for (int i = 0; i < 21; ++i) {
        hold[i] = pts[i];
        hold[21 + i] = wrist0.apply(neutral_rest_[i]);
        hold[42 + i] = wrist0.apply(open_rest_[i]);
    }
    // the two cameras that see the most of the hand, in the cameras' order
    std::vector<std::pair<int, const Camera *>> ranked;
    for (const auto &[name, cam] : cams) {
        if (!images.count(name)) continue;
        const int v = quest::visible_points(*cam, pts, 21);
        if (v >= kMinVisible) ranked.push_back({v, cam});
    }
    std::stable_sort(ranked.begin(), ranked.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
    if (ranked.size() > 2) ranked.resize(2);
    const bool sizing = sizes_.size() < kSizeQuick || (sizes_.size() < kSizeFinal && st.turn % 8 == 0);
    if (s_.one_view && ranked.size() == 2 && !sizing) ranked.erase(ranked.begin() + (st.turn & 1));
    ++st.turn;
    for (const auto &[name, cam] : cams)
        for (const auto &r : ranked) {
            CropCamera c;
            if (r.second != cam || !quest::make_crop(*cam, hold, 63, hand.right, {0, 1, 0},
                                                     s_.focal, c))
                continue;
            job.crops.push_back(c), job.cams.push_back(cam);
        }
    if (job.crops.empty()) {
        ++stats.no_crop;
        st.has_mem = false;
        return false;
    }
    job.hand = &hand, job.st = &st;
    const int V = job.V();
    job.xf_view = {"xf_view", {1, V, 4, 4}, {}}, job.xf_canon = {"xf_canon", {1, 4, 4}, {}};
    job.mem_in = {"mem_in", mem_shape_, {}}, job.xf_mem = {"xf_mem", {1, 4, 4}, {}};
    std::vector<Mat4> S(size_t(V), Mat4{});
    job.E.resize(size_t(V));
    for (int v = 0; v < V; ++v)
        S[size_t(v)] = Mat4::scale(1, 1, job.crops[size_t(v)].f / 200.0), job.E[size_t(v)] = job.crops[size_t(v)].world_to_eye;
    if (V == 1) {
        put(job.xf_view, S[0]);
    } else {
        const Mat4 s0e0 = S[0].inverse() * job.E[0];
        for (int v = 0; v < V; ++v) put(job.xf_view, s0e0 * (job.E[size_t(v)].inverse() * S[size_t(v)]));
        put(job.xf_canon, S[0]);
    }
    if (st.has_mem && st.mem.size() == mem_size_) {
        job.mem_in.data = st.mem;
        put(job.xf_mem, job.E[0] * st.prev_cam0.inverse());
    } else {
        job.mem_in.data.assign(mem_size_, 0.0f);
        put(job.xf_mem, Mat4{});
    }
    return true;
}

void QuestHands::infer(std::vector<Job> &jobs) {
    for (Job &job : jobs)   // (the sizing model changes the skeleton: first; one_view's two-view steps are its 8th)
        if (job.V() == 2 && sizes_.size() < kSizeFinal &&
            (sizes_.size() < kSizeQuick || s_.one_view || ++size_calls_ % 8 == 0))
            measure_size(job);
    const Tensor &axes = axes_tensor_, &rest = rest_tensor_;
    if (jobs.size() == 1) {
        infer(jobs[0], axes, rest);
        return;
    }
    if (pool_) {
        std::vector<std::function<void()>> tasks;
        tasks.reserve(jobs.size());
        for (size_t k = 0; k < jobs.size(); ++k) tasks.push_back([&, k] { infer(jobs[k], axes, rest); });
        pool_->run(tasks);
        return;
    }
    std::vector<std::thread> others;
    std::vector<size_t> here = {0};   // the jobs run on this thread (a thread that can't start: its job too)
    for (size_t k = 1; k < jobs.size(); ++k) {
        try {
            others.emplace_back([&, k] { infer(jobs[k], axes, rest); });
        } catch (const std::system_error &) {
            here.push_back(k);
        }
    }
    for (size_t k : here)
        if (k < jobs.size()) infer(jobs[k], axes, rest);
    for (std::thread &t : others) t.join();
}

void QuestHands::infer(Job &job, const Tensor &axes, const Tensor &rest) {
    Tensor ax = axes, re = rest;
    std::vector<Tensor *> ins = {&job.views, &job.xf_view, &job.mem_in, &job.xf_mem, &ax, &re};
    if (job.V() == 2) ins.push_back(&job.xf_canon);
    std::vector<Tensor *> outs = {&job.ja, &job.wp, &job.sg, &job.mo};
    if (existence_) outs.push_back(&job.he);
    OrtModel &net = job.features ? head_[job.V() - 1] : net_[job.V() - 1];
    job.ran = net.run(ins, outs, job.err) && job.ja.data.size() >= 20 && job.wp.data.size() >= 21 &&
              job.mo.data.size() == mem_size_;
}

void QuestHands::finish(Job &job, int64_t t_ns) {
    State &st = *job.st;
    Hand &hand = *job.hand;
    const int V = job.V();
    const Tensor &ja = job.ja, &wp = job.wp, &sg = job.sg, &mo = job.mo, &he = job.he;
    if (!job.ran) {
        const std::string &err = job.err;
        if (err != last_err_) std::fprintf(stderr, "ft-hands: quest model: %s\n", err.empty() ? "short output" : err.c_str());
        last_err_ = err;
        ++stats.errors;
        st.has_mem = false;
        return;
    }
    // an output that isn't numbers would stay in the filter for as long as the hand is held: a failed run
    for (size_t i = 0; i < 21; ++i)
        if (!std::isfinite(wp.data[i]) || (i < 20 && !std::isfinite(ja.data[i]))) {
            if (last_err_ != "not numbers") std::fprintf(stderr, "ft-hands: quest model: an output that isn't numbers\n");
            last_err_ = "not numbers";
            ++stats.errors;
            st.has_mem = false;
            return;
        }
    quest::Angles angles{};
    for (int j = 0; j < 20; ++j) angles[size_t(j)] = ja.data[size_t(j)];
    V3 wpts[7];
    for (int i = 0; i < 7; ++i) wpts[i] = {wp.data[size_t(i * 3)], wp.data[size_t(i * 3 + 1)], wp.data[size_t(i * 3 + 2)]};
    const Mat4 wrist = job.E[0].inverse() * quest::procrustes(skel_.wrist_rigid.data(), wpts, 7);

    double sigma = 0;
    for (size_t i = 0; i < 21 && i < sg.data.size(); ++i) sigma += sg.data[i] / 21;
    st.doubt = sigma;
    const double existence = existence_ && !he.data.empty() ? he.data[0] : 1.0;
    const bool exists = existence >= s_.existence_min, sure = exists && sigma <= s_.doubt_sigma;
    hand.exists = exists;
    // the model's memory goes on only from a view with a hand in it (one without would seed the next)
    st.has_mem = exists;
    if (exists) st.mem = mo.data, st.prev_cam0 = job.E[0];
    stats.unsure += !sure;
    if (!keep_points(sure, exists, job.held, s_.grace, st.doubted)) return;
    stats.kept += !sure;
    const quest::Points mp = quest::to_mediapipe(skel_.skin(angles, wrist), skel_.thumb_base(wrist));
    double apart = 0;
    for (int i = 0; i < 21; ++i) apart += norm(mp[size_t(i)] - hand.pts[i]) * 1000 / 21;
    stats.apart_mm += apart;
    std::copy(mp.begin(), mp.end(), hand.pts);
    hand.sure = st.sure = true;
    const bool sigmas = sg.data.size() >= 21;
    if (s_.filter) {
        if (!job.held) st.filter = QuestFilter(s_.filter_params);   // led afresh: start over
        const QuestFilter::Pose &f = st.filter.step(t_ns / 1e9, {angles, wrist}, sigmas ? sg.data.data() : nullptr);
        const quest::Points fp = quest::to_mediapipe(skel_.skin(f.angles, f.wrist), skel_.thumb_base(f.wrist));
        std::copy(fp.begin(), fp.end(), hand.smooth);
        // (led afresh, the filter knows no velocity yet: the hand keeps the one Frametop's filter gave it, which the
        // Tracker put in palm_vel)
        if (job.held) hand.palm_vel = st.filter.velocity_at((fp[0] + fp[5] + fp[9] + fp[13] + fp[17]) * 0.2);
        hand.smoothed = true;
    }
    if (on_run) {
        Run r;
        r.id = hand.id, r.right = hand.right, r.t_ns = t_ns, r.angles = angles, r.wrist = wrist, r.scale = scale_;
        if (sigmas) std::copy(sg.data.begin(), sg.data.begin() + 21, r.sigma);
        on_run(r);
    }
    ++stats.used;
    stats.two_view += V == 2;
}

bool keep_points(bool sure, bool exists, bool held, int grace, int &doubted) {
    if (sure) {
        doubted = 0;
        return true;
    }
    if (exists && held && doubted < grace) {
        ++doubted;
        return true;
    }
    doubted = 0;
    return false;
}

bool publish_hand(bool lead, bool led, bool fallback) { return !lead || led || fallback; }

// Meta's sizing head on a two-view job's views: one sample; the skeleton follows their median.
void QuestHands::measure_size(const Job &job) {
    OrtModel &net = job.features ? scale_head_ : scale_net_;
    Tensor views = job.views, xv = job.xf_view, xc = job.xf_canon,
           mem{"mem_in", mem_shape_, std::vector<float>(mem_size_, 0.0f)}, xm{"xf_mem", {1, 4, 4}, {}},
           out{net.output_names().empty() ? "" : net.output_names()[0], {}, {}};
    put(xm, Mat4{});
    std::string err;
    if (out.name.empty() || !net.run({&views, &xv, &xc, &mem, &xm}, {&out}, err) || out.data.empty()) {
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
    update_skel_cache();
}

void QuestHands::log_stats(int64_t t_ns) {
    const Stats &last = logged_;
    if (log_ns_ && t_ns - log_ns_ < 10'000'000'000) return;
    if (log_ns_) {
        const int calls = stats.calls - last.calls;
        std::fprintf(stderr,
                     "ft-hands: quest model: %d hand frames, %d used (%d two-view), %d unsure (%d of them used), "
                     "%d without a crop, "
                     "%d errors, %.1f ms a hand, views' backbone %d on the NPU and %d on the CPU, %.1f mm from the "
                     "points it was given; hand size x%.3f from %zu samples\n",
                     calls, stats.used - last.used, stats.two_view - last.two_view, stats.unsure - last.unsure,
                     stats.kept - last.kept,                      stats.no_crop - last.no_crop, stats.errors - last.errors,
                     calls ? (stats.ms - last.ms) / calls : 0.0, stats.npu_views - last.npu_views,
                     stats.cpu_views - last.cpu_views,
                     stats.used > last.used ? (stats.apart_mm - last.apart_mm) / (stats.used - last.used) : 0.0, scale_,
                     sizes_.size());
    }
    logged_ = stats, log_ns_ = t_ns;
}

std::unique_ptr<QuestHands> make_quest_hands(const std::string &dir, const std::string &ort, bool int8, int threads) {
    QuestSettings s;
    s.dir = dir, s.ort_lib = ort, s.int8 = int8;
    if (s.ort_lib.empty()) s.ort_lib = QuestHands::image_runtime();
    if (s.ort_lib.empty()) s.ort_lib = QuestHands::source_runtime();
    s.threads = std::clamp(threads, 1, 4);
    auto q = std::make_unique<QuestHands>();
    std::string err;
    if (s.ort_lib.empty())
        err = "no ONNX Runtime: none in the image, and Frametop Voice isn't built in this tree (HANDS_QUEST_ORT names one)";
    if (!err.empty() || !q->load(s, err)) {
        std::fprintf(stderr, "ft-hands: Quest hand model not used: %s\n", err.c_str());
        return nullptr;
    }
    std::printf("Quest hand model: %s (%s, %d threads%s), ONNX Runtime %s\n", dir.c_str(), int8 ? "int8" : "float",
                s.threads, q->has_heads() ? "; its heads, for the backbone on the NPU" : "", s.ort_lib.c_str());
    return q;
}
