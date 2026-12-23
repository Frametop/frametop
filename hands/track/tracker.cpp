#include "tracker.h"
#include "handsmooth.h"
#include "pointsfit.h"
#include "questhands.h"
#include "twins.h"

#include <pthread.h>
#include <sched.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>

namespace {

// where arms start, head frame: below and slightly behind the eyes
const V3 kShoulders[2] = {{0.17, -0.25, 0.08}, {-0.17, -0.25, 0.08}};
// landmark pairs across the palm, rigid enough for single-view depth
const int kPalmPairs[][2] = {{0, 5}, {0, 9}, {0, 13}, {0, 17}, {5, 17}, {5, 13}, {9, 17}, {1, 17}, {1, 5}};
constexpr int64_t kSmoothGapNs = 300'000'000;   // a hand unseen longer is back after a gap: its filter starts over
constexpr double kFastSpeed = 0.25;    // m/s
constexpr double kSearchInterval = 0.2;
// With one view, the hand's distance from the camera comes from how big it looks, which
// is off by 10-30% and wanders ~10% between frames. Its direction is exact. So a hand that
// was just located keeps its distance, drifting toward the one-view guess by this much a frame.
constexpr double kMonoDepthGain = 0.1;
// Is a triangulated hand as far from each camera as its apparent size says? With the
// model's average hand, clean stereo pairs measure 0.71-1.51 times the one-view distance
// (5-95%, median 1.16); pairs of two different hands mostly far less.
constexpr double kSizePrior = 1.16, kRatioLo = 0.6, kRatioHi = 1.9;
// The wearer's hand size (Tracker::user_scale) moves at most this far a clean stereo frame once
// it has settled: 0.005 in 100 frames (about 3 s of a moving hand). 0.0005 until 2026-11-20 let
// it swing between 1.16 and 1.34 within minutes live, which is the per-frame reading's own noise.
constexpr double kUserScaleStep = 0.00005;

double ms_since(std::chrono::steady_clock::time_point t) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
}

bool is_color(const Camera &c) { return c.name.rfind("color", 0) == 0; }   // Arcturus, 145 degree image circle
// The wide cameras: the side ones and the color ones
bool is_slam(const Camera &c) { return c.name.rfind("slam", 0) == 0 || is_color(c); }

V2 palm_centre(const Landmarks &lm) { return lm.pts[9]; }

// Two views in one camera on the same hand: the landmark model puts the same points on
// it from both crops, even when the crops differ.
bool same_hand(const Landmarks &a, const Landmarks &b, double size) {
    double d = 0;
    for (int i = 0; i < 21; ++i) d += norm(a.pts[i] - b.pts[i]) / 21;
    return norm(palm_centre(a) - palm_centre(b)) < 0.5 * size || d < 0.25 * size;
}

double hand_size(const Landmarks &lm) {
    double lo[2] = {1e9, 1e9}, hi[2] = {-1e9, -1e9};
    for (const V2 &p : lm.pts)
        for (int k = 0; k < 2; ++k) lo[k] = std::min(lo[k], p[k]), hi[k] = std::max(hi[k], p[k]);
    return std::max(hi[0] - lo[0], hi[1] - lo[1]);
}

// Motion-gating constants for CPU palm-search tiles: sample a 4x4 grid of 4x4-averaged
// blocks (~0.2 us/tile, ~8 us total) so local hand entry stands out over head jitter/pan.
constexpr int64_t kTileRefreshNs = 4'000'000'000;   // safety refresh even if blocks look static
constexpr int64_t kQuietStaticNs = 650'000'000;     // 1 background tile / 0.65 s when static
constexpr int64_t kQuietDriftNs  = 450'000'000;     // 1 background tile / 0.45 s on uniform head pan
constexpr int kTileLocalMin = 14;                   // min mean-adjusted block delta for local motion
constexpr int kTileLocalExcess = 10;                // above camera median (rejects global head pan)
constexpr int kTileStaticMax = 7;                   // below this across all tiles: scene is static
constexpr int kQuestThrottleAfter = 4;              // consecutive Quest rejections before 10 Hz pacing
constexpr int kQuestDropAbsent = 6;                 // consecutive !exists on never-led hand -> drop ghost
constexpr int64_t kQuestRetryNs = 100'000'000;      // 10 Hz fallback retry while Quest stays unsure

int sample_tile_blocks(const Image &img, V2 center, double size, uint8_t out[16], int &x0, int &y0, int &span_x, int &span_y) {
    const int half = int(size * 0.5);
    x0 = std::clamp(int(center[0]) - half, 0, std::max(0, img.width - 1));
    y0 = std::clamp(int(center[1]) - half, 0, std::max(0, img.height - 1));
    const int x1 = std::clamp(int(center[0]) + half, x0, std::max(0, img.width - 1));
    const int y1 = std::clamp(int(center[1]) + half, y0, std::max(0, img.height - 1));
    span_x = std::max(1, x1 - x0);
    span_y = std::max(1, y1 - y0);
    int xs[16], ys[16];
    for (int i = 0; i < 16; ++i) {
        xs[i] = x0 + (i * 2 + 1) * span_x / 32;
        ys[i] = y0 + (i * 2 + 1) * span_y / 32;
    }
    int total = 0;
    for (int by = 0; by < 4; ++by) {
        const uint8_t *r0 = img.data + size_t(ys[by * 4 + 0]) * img.stride;
        const uint8_t *r1 = img.data + size_t(ys[by * 4 + 1]) * img.stride;
        const uint8_t *r2 = img.data + size_t(ys[by * 4 + 2]) * img.stride;
        const uint8_t *r3 = img.data + size_t(ys[by * 4 + 3]) * img.stride;
        for (int bx = 0; bx < 4; ++bx) {
            const int x_0 = xs[bx * 4 + 0], x_1 = xs[bx * 4 + 1], x_2 = xs[bx * 4 + 2], x_3 = xs[bx * 4 + 3];
            const int s = int(r0[x_0]) + r0[x_1] + r0[x_2] + r0[x_3] +
                          r1[x_0] + r1[x_1] + r1[x_2] + r1[x_3] +
                          r2[x_0] + r2[x_1] + r2[x_2] + r2[x_3] +
                          r3[x_0] + r3[x_1] + r3[x_2] + r3[x_3];
            const int v = (s + 8) >> 4;
            out[by * 4 + bx] = uint8_t(v);
            total += v;
        }
    }
    return total >> 4;
}

long cpu_max_freq(int cpu) {
    char path[96];
    std::snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", cpu);
    long f = 0;
    if (FILE *fp = std::fopen(path, "r")) {
        if (std::fscanf(fp, "%ld", &f) != 1) f = 0;
        std::fclose(fp);
    }
    return f;
}

}  // namespace

// ---------------------------------------------------------------------------- pool

Pool::Pool(int threads, const std::vector<int> &cpus) {
    // Place the fastest core (e.g., Cortex-X4) first so 1- and 2-job batches always land there.
    std::vector<int> ordered = cpus;
    std::stable_sort(ordered.begin(), ordered.end(), [](int a, int b) { return cpu_max_freq(a) > cpu_max_freq(b); });
    for (int i = 0; i < threads; ++i) threads_.emplace_back(&Pool::loop, this, ordered[size_t(i) % ordered.size()], i);
}

Pool::~Pool() {
    {
        std::lock_guard<std::mutex> l(mu_);
        stop_ = true;
    }
    wake_.notify_all();
    for (auto &t : threads_) t.join();
}

void Pool::loop(int cpu, int idx) {
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(cpu, &set);
    pthread_setaffinity_np(pthread_self(), sizeof set, &set);   // ignored if not allowed
    std::unique_lock<std::mutex> l(mu_);
    for (;;) {
        wake_.wait(l, [&] { return stop_ || (jobs_ && next_ < jobs_->size() && size_t(idx) < jobs_->size()); });
        if (stop_) return;
        auto &job = (*jobs_)[next_++];
        l.unlock();
        job();
        l.lock();
        if (++finished_ == jobs_->size()) done_.notify_all();
    }
}

void Pool::run(std::vector<std::function<void()>> &jobs) {
    if (jobs.empty()) return;
    std::unique_lock<std::mutex> l(mu_);
    jobs_ = &jobs, next_ = 0, finished_ = 0;
    wake_.notify_all();
    done_.wait(l, [&] { return finished_ == jobs.size(); });
    jobs_ = nullptr;
}

// ------------------------------------------------------------------------- tracker

void Tracker::note(const char *fmt, ...) const {
    if (!trace_) return;
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    trace_->push_back(buf);
}

Tracker::Tracker(const std::map<std::string, Camera> &cams, const Nets &nets, Pool &pool, int max_views)
    : nets_(nets), pool_(pool), max_views_(max_views) {
    for (const auto &[name, cam] : cams) {
        cams_[name] = &cam;
        if (is_slam(cam)) {
            add_tiles(cam, 0.45, 3, 3);
            add_tiles(cam, 0.65, 2, 2);
            add_tiles(cam, 1.0, 1, 1);   // hands close to the face fill much of the frame
        } else {
            add_tiles(cam, 0.6, 3, 2);
            add_tiles(cam, 1.0, 1, 1);
        }
    }
}

// turn a crop so the expected shoulder-to-hand direction at p points up
double Tracker::tile_rotation(const Camera &cam, V3 p) const {
    const V3 d = unit(p - kShoulders[p[0] > 0 ? 0 : 1]);
    const V2 a = cam.project(p, nullptr), b = cam.project(p + d * 0.05, nullptr);
    return std::atan2(b[0] - a[0], -(b[1] - a[1]));
}

void Tracker::add_tiles(const Camera &cam, double frac, int gx, int gy) {
    const double s = frac * std::max(cam.width, cam.height);
    for (int i = 0; i < gx; ++i)
        for (int j = 0; j < gy; ++j) {
            const double x = gx > 1 ? s / 2 + (cam.width - s) * i / (gx - 1) : cam.width / 2.0;
            const double y = gy > 1 ? s / 2 + (cam.height - s) * j / (gy - 1) : cam.height / 2.0;
            Tile t{&cam, {x, y}, s, 0, 0};
            // turn the crop so the expected shoulder-to-hand direction points up
            const V3 ray = cam.ray(t.center), p = cam.origin + ray * 0.45;
            const V3 d = unit(p - kShoulders[p[0] > 0 ? 0 : 1]);
            const V2 a = cam.project(p, nullptr), b = cam.project(p + d * 0.05, nullptr);
            t.rotation = std::atan2(b[0] - a[0], -(b[1] - a[1]));
            t.weight = std::max(0.15, dot(ray, unit(V3{0, -0.45, -0.9})));
            tiles_.push_back(t);
        }
}

bool Tracker::blind(int id, int64_t until_ns, int keep) {
    const auto h = hands_.find(id);
    if (h == hands_.end() || !h->second.has_pts) return false;
    blind_id_ = id, blind_keep_ = keep, blind_until_ = until_ns, blind_at_ = h->second.pts[9];
    note("blind %d", id);
    return true;
}

bool Tracker::stack(int id, int onto) {
    if (id == onto || !quest_led_.count(id) || !quest_led_.count(onto)) return false;
    const auto a = hands_.find(id), b = hands_.find(onto);
    if (a == hands_.end() || b == hands_.end()) return false;
    Hand &h = a->second;
    const Hand &o = b->second;
    std::copy(o.pts, o.pts + 21, h.pts);
    h.dpalm = o.dpalm;
    h.right_score = o.right_score, h.side_evidence = o.side_evidence, h.side = o.side;
    note("stack %d on %d", id, onto);
    return true;
}

std::vector<std::string> Tracker::describe_tiles() const {
    std::vector<std::string> out;
    for (size_t i = 0; i < tiles_.size(); ++i) {
        const Tile &t = tiles_[i];
        char buf[200];
        std::snprintf(buf, sizeof buf, "tile %zu %s %.0f %.0f size %.0f rot %.2f weight %.2f", i, t.cam->name.c_str(), t.center[0],
                      t.center[1], t.size, t.rotation, t.weight);
        out.push_back(buf);
    }
    return out;
}

std::map<std::string, std::vector<profile::TileStat>> Tracker::tile_stats() const {
    std::map<std::string, std::vector<profile::TileStat>> out;
    for (size_t i = 0; i < tiles_.size(); ++i)
        out[tiles_[i].cam->name].push_back(i < tile_stats_.size() ? tile_stats_[i] : profile::TileStat{});
    return out;
}

// A camera whose tiles aren't as many as the record has (another tile layout) starts afresh.
void Tracker::seed_tile_stats(const std::map<std::string, std::vector<profile::TileStat>> &stats) {
    tile_stats_.assign(tiles_.size(), {});
    std::map<std::string, size_t> count, next;
    for (const Tile &t : tiles_) ++count[t.cam->name];
    for (size_t i = 0; i < tiles_.size(); ++i) {
        const std::string &cam = tiles_[i].cam->name;
        const auto it = stats.find(cam);
        const size_t k = next[cam]++;
        if (it != stats.end() && it->second.size() == count[cam]) tile_stats_[i] = it->second[k];
    }
}

double Tracker::start_scale() const {
    if (!user_scale_on_) return 1.0;
    double sum = 0;
    int n = 0;
    for (int s = 0; s < 2; ++s) {
        const profile::Running &r = user_scale_[s].settled() ? user_scale_[s] : prior_scale_[s];
        if (r.settled()) sum += r.value, ++n;
    }
    return n ? sum / n : 1.0;
}

double Tracker::interval() const {
    double fastest = -1;
    for (const auto &[id, h] : hands_)
        if (h.seen_ns == last_ns_) fastest = std::max(fastest, norm(h.dpalm));   // filtered: noise isn't speed
    return fastest < 0 ? 1 / 5.0 : full_rate_ || fastest > kFastSpeed ? 1 / max_hz_ : 2 / max_hz_;
}

bool Tracker::inside(const Camera &cam, V2 uv) const {
    const double m = 0.12;
    return uv[0] >= m * cam.width && uv[0] <= (1 - m) * cam.width && uv[1] >= m * cam.height &&
           uv[1] <= (1 - m) * cam.height && cam.off_axis(uv) < (is_color(cam) ? 70.0 : is_slam(cam) ? 80.0 : 75.0);
}

void Tracker::run_landmarks(const std::map<std::string, Image> &images, std::vector<View *> &views) {
    if (views.empty()) return;
    const auto t0 = std::chrono::steady_clock::now();
    if (batch_) {
        std::vector<const Image *> imgs;
        std::vector<Roi> rois;
        std::vector<int> hands;
        std::vector<Landmarks> out;
        for (View *v : views)
            imgs.push_back(&images.at(v->cam->name)), rois.push_back(v->roi), hands.push_back(v->hand);
        if (batch_->run(imgs, rois, hands, out)) {
            for (size_t i = 0; i < views.size(); ++i) {
                views[i]->lm = out[i];
                views[i]->has_lm = true;
                views[i]->fresh = true;
            }
            stats.npu_calls += int(views.size());
            stats.hand_calls += int(views.size());
            stats.hand_ms += ms_since(t0);
            ++stats.hand_batches;
            return;
        }
        stats.npu_fallbacks += int(views.size());
    }
    std::vector<std::function<void()>> jobs;
    for (View *v : views) {
        const Image &img = images.at(v->cam->name);
        jobs.push_back([this, v, &img] {
            v->lm = nets_.landmarks(img, v->roi);
            v->has_lm = true;
            v->fresh = true;
        });
    }
    pool_.run(jobs);
    stats.hand_calls += int(views.size());
    stats.hand_ms += ms_since(t0);
    ++stats.hand_batches;
}

bool Tracker::single_view(const Camera &cam, const Landmarks &lm, double scale, V3 out[21]) {
    V3 rays[21];
    for (int i = 0; i < 21; ++i) rays[i] = cam.ray(lm.pts[i]);
    std::vector<std::pair<double, double>> est;   // (depth, weight)
    for (const auto &pr : kPalmPairs) {
        const int i = pr[0], j = pr[1];
        const double d = std::hypot(lm.world[i][0] - lm.world[j][0], lm.world[i][1] - lm.world[j][1]) * scale;
        const double a = std::acos(std::clamp(dot(rays[i], rays[j]), -1.0, 1.0));
        if (a > 1e-3 && d > 0.01) est.push_back({d / a, d});
    }
    if (est.empty()) return false;
    std::sort(est.begin(), est.end());
    double total = 0, acc = 0, depth = est.back().first;
    for (auto &e : est) total += e.second;
    for (auto &e : est)
        if ((acc += e.second) >= total / 2) { depth = e.first; break; }
    double zmean = 0;
    for (int i = 0; i < 21; ++i) zmean += lm.world[i][2] / 21;
    for (int i = 0; i < 21; ++i) out[i] = cam.origin + rays[i] * (depth + (lm.world[i][2] - zmean) * scale);
    return true;
}

// A triangulated hand is in front of each camera, as far as its apparent size says (see
// kSizePrior). Returns how far off that is (the sum of |log| ratios), or -1 if implausible.
double Tracker::size_misfit(const std::vector<const View *> &views, const V3 *pts) const {
    double misfit = 0;
    for (const View *v : views) {
        V3 mono[21];
        // along the view's own ray (fisheye: a hand near the image edge is far off the axis)
        if (dot(pts[9] - v->cam->origin, v->cam->ray(v->lm.pts[9])) < 0.08) return -1;
        if (!single_view(*v->cam, v->lm, 1.0, mono)) continue;
        const double r = norm(pts[9] - v->cam->origin) / norm(mono[9] - v->cam->origin);
        if (r < kRatioLo || r > kRatioHi) return -1;
        misfit += std::fabs(std::log(r / kSizePrior));
    }
    return misfit;
}

bool Tracker::hand_3d(Hand &hand, std::vector<View *> views, int64_t t_ns) {
    views.erase(std::remove_if(views.begin(), views.end(), [](View *v) { return !v->has_lm || !v->fresh; }), views.end());
    if (views.empty()) return false;
    if (views.size() >= 2) {
        const int n = int(views.size());
        std::vector<V3> origins(n), dirs(n);
        std::vector<double> w(n), res(21);
        V3 pts[21];
        for (int k = 0; k < 21; ++k) {
            for (int v = 0; v < n; ++v) {
                origins[v] = views[v]->cam->origin;
                dirs[v] = views[v]->cam->ray(views[v]->lm.pts[k]);
                w[v] = views[v]->lm.presence;
            }
            pts[k] = triangulate(origins.data(), dirs.data(), w.data(), n, &res[k]);
        }
        double res_pt[21];
        std::copy(res.begin(), res.end(), res_pt);
        std::nth_element(res.begin(), res.begin() + 10, res.end());
        const double residual = res[10];
        // the views disagree: two different hands; keep the stronger. Rays to two different
        // hands can pass close to each other near the cameras, so check the distance too.
        if (residual > 0.03 || size_misfit({views.begin(), views.end()}, pts) < 0) {
            View *best = *std::max_element(views.begin(), views.end(),
                                           [](View *a, View *b) { return a->lm.presence < b->lm.presence; });
            // a view that disagrees but sits where this hand already is in its camera is this hand
            // misread: drop it (-2), and the hand-over gives a fresh crop next frame
            for (View *v : views) {
                if (v == best) continue;
                v->hand = -1;
                if (!misread_guard_ || !hand.has_pts) continue;
                double z;
                const V2 at = v->cam->project(hand.pts[9], &z);
                if (z > 0 && norm(at - palm_centre(v->lm)) < 0.5 * hand_size(v->lm)) v->hand = -2;
            }
            ++stats.splits;
            note("split %d residual %.3f keep %s", hand.id, residual, best->cam->name.c_str());
            return hand_3d(hand, {best}, t_ns);
        }
        // learn how big this user's hand is compared to the model's average hand
        std::vector<double> t, m;
        const Landmarks &ref = views[0]->lm;
        for (const auto &pr : kPalmPairs) {
            t.push_back(norm(pts[pr[0]] - pts[pr[1]]));
            m.push_back(norm(V3{ref.world[pr[0]][0], ref.world[pr[0]][1], ref.world[pr[0]][2]} -
                             V3{ref.world[pr[1]][0], ref.world[pr[1]][1], ref.world[pr[1]][2]}));
        }
        std::nth_element(t.begin(), t.begin() + t.size() / 2, t.end());
        std::nth_element(m.begin(), m.begin() + m.size() / 2, m.end());
        if (m[m.size() / 2] > 0 && residual < 0.008) {   // only from clean matches
            const double r = std::clamp(t[t.size() / 2] / m[m.size() / 2], profile::kScaleMin, profile::kScaleMax);
            hand.scale += 0.1 * (r - hand.scale);
            // and the wearer's, once the hand has been seen long enough for its side to be known
            if (hand.frames >= 5) user_scale_[hand.right()].add(r, kUserScaleStep);
        }
        std::copy(pts, pts + 21, hand.pts);
        hand.residual = residual;
        std::copy(res_pt, res_pt + 21, hand.res_pt);
        hand.eye = {0, 0, 0};
        for (View *v : views) hand.eye = hand.eye + v->cam->origin * (1.0 / views.size());
        hand.ncams = std::min(int(views.size()), skel::kMaxCams);
        for (int v = 0; v < hand.ncams; ++v) hand.cams[v] = views[v]->cam->origin;
        for (View *v : views) {
            V3 mono[21];
            if (!single_view(*v->cam, v->lm, hand.scale, mono)) continue;
            const V3 o = v->cam->origin;
            stats.mono_ratio.push_back({hand.id, norm(mono[9] - o) / norm(pts[9] - o)});
            if (hand.frames < 10) stats.mono_ratio_new.push_back(norm(mono[9] - o) / norm(pts[9] - o));
        }
    } else {
        const Camera &cam = *views[0]->cam;
        V3 pts[21];
        if (!single_view(cam, views[0]->lm, hand.scale, pts)) return false;
        const double guess = norm(pts[9] - cam.origin);
        if (hand.has_pts && t_ns - hand.seen_ns < 300'000'000 && guess > 0) {
            const double was = norm(hand.pts[9] - cam.origin), d = was + kMonoDepthGain * (guess - was);
            for (V3 &p : pts) p = cam.origin + (p - cam.origin) * (d / guess);
        }
        std::copy(pts, pts + 21, hand.pts);
        hand.residual = -1;
        std::fill(hand.res_pt, hand.res_pt + 21, -1.0);
        hand.eye = cam.origin;
        hand.cams[0] = cam.origin, hand.ncams = 1;
    }
    hand.has_pts = true;
    hand.nviews = int(views.size());
    for (View *v : views) {
        hand.right_score += 0.2 * (v->lm.right - hand.right_score);
        const double r = std::clamp(v->lm.right, 0.05, 0.95);
        hand.side_evidence = 0.95 * hand.side_evidence + std::log(r / (1 - r));
    }
    return true;
}

// How badly two views in different cameras fit one hand: the rays should meet, each view's
// apparent size should match its distance, and the model should call both the same hand
// (left or right). Negative if they can't be one hand. Side by side hands sit on the same
// epipolar lines of the side cameras, so the distance check is what tells them apart.
double Tracker::pair_cost(const View &a, const View &b) const {
    V3 pts[21];
    std::vector<double> res(21);
    for (int k = 0; k < 21; ++k) {
        const V3 o[2] = {a.cam->origin, b.cam->origin};
        const V3 d[2] = {a.cam->ray(a.lm.pts[k]), b.cam->ray(b.lm.pts[k])};
        const double w[2] = {a.lm.presence, b.lm.presence};
        pts[k] = triangulate(o, d, w, 2, &res[k]);
    }
    std::nth_element(res.begin(), res.begin() + 10, res.end());
    if (res[10] > 0.03) return -1;
    const double misfit = size_misfit({&a, &b}, pts);
    return misfit < 0 ? -1 : res[10] / 0.01 + misfit + std::fabs(a.lm.right - b.lm.right);
}

// Which views in two cameras are the same hand: every way of pairing them up (a few views
// each), scored with pair_cost. Keeps the hands' pairing unless another is clearly better,
// then relabels the views, keeping the longer-tracked hand's id.
void Tracker::associate() {
    constexpr double kPairBonus = 2.0, kBetter = 0.3;
    std::vector<const Camera *> cams;
    for (View &v : views_)
        if (std::find(cams.begin(), cams.end(), v.cam) == cams.end()) cams.push_back(v.cam);
    std::sort(cams.begin(), cams.end(), [](const Camera *a, const Camera *b) { return a->name < b->name; });
    for (size_t i = 0; i < cams.size(); ++i)
        for (size_t j = i + 1; j < cams.size(); ++j) {
            std::vector<View *> A, B;
            for (View &v : views_) {
                if (!v.fresh) continue;
                if (v.cam == cams[i]) A.push_back(&v);
                else if (v.cam == cams[j]) B.push_back(&v);
            }
            if (A.empty() || B.empty() || A.size() > 3 || B.size() > 3) continue;
            std::vector<std::vector<double>> c(A.size(), std::vector<double>(B.size()));
            for (size_t x = 0; x < A.size(); ++x)
                for (size_t y = 0; y < B.size(); ++y) c[x][y] = pair_cost(*A[x], *B[y]);
            auto score = [&](const std::vector<int> &m) {   // m[x]: A[x]'s partner in B, or -1
                double s = 0;
                for (size_t x = 0; x < A.size(); ++x)
                    if (m[x] >= 0 && c[x][m[x]] >= 0) s += c[x][m[x]] - kPairBonus;
                return s;
            };
            std::vector<int> cur(A.size(), -1);
            for (size_t x = 0; x < A.size(); ++x)
                for (size_t y = 0; y < B.size(); ++y)
                    if (A[x]->hand == B[y]->hand) cur[x] = int(y);
            std::vector<int> best = cur, m(A.size(), -1);
            double best_score = score(cur);
            const double cur_score = best_score;
            std::function<void(size_t, unsigned)> walk = [&](size_t x, unsigned used) {
                if (x == A.size()) {
                    const double sc = score(m);
                    if (sc < best_score) best_score = sc, best = m;
                    return;
                }
                m[x] = -1;
                walk(x + 1, used);
                for (size_t y = 0; y < B.size(); ++y)
                    if (!(used >> y & 1) && c[x][y] >= 0) {
                        m[x] = int(y);
                        walk(x + 1, used | 1u << y);
                    }
                m[x] = -1;
            };
            walk(0, 0);
            if (best == cur || best_score > cur_score - kBetter) continue;
            auto frames = [&](int id) {
                const auto h = hands_.find(id);
                return h == hands_.end() ? -1 : h->second.frames;
            };
            for (size_t x = 0; x < A.size(); ++x) {
                if (best[x] < 0) continue;
                View *a = A[x], *b = B[best[x]];
                int id = a->hand;
                bool free = true;   // b's hand isn't another A view's
                for (size_t x2 = 0; x2 < A.size(); ++x2) free = free && (x2 == x || A[x2]->hand != b->hand);
                if (free && frames(b->hand) > frames(id)) id = b->hand;
                a->hand = b->hand = id;
            }
            // a B view left unpaired that still shares a hand with an A view starts its own
            for (size_t y = 0; y < B.size(); ++y) {
                if (std::find(best.begin(), best.end(), int(y)) != best.end()) continue;
                bool shared = false;
                for (View *a : A) shared = shared || a->hand == B[y]->hand;
                if (!shared) continue;
                B[y]->hand = next_id_++;
                hands_[B[y]->hand].id = B[y]->hand;
                ++stats.created;
            }
            ++stats.merged;
            note("repair %s %s", cams[i]->name.c_str(), cams[j]->name.c_str());
        }
}

std::vector<const Hand *> Tracker::step(const std::map<std::string, Image> &images, int64_t t_ns) {
    const auto t_step = std::chrono::steady_clock::now();
    ++stats.sets;
    // the detector's palms posted last step, before this step's other NPU requests
    const double det_blocked = rounds_ ? rounds_->blocked_ms : 0;
    if (rounds_) rounds_->begin_step();
    // Views in cameras without a frame in this set wait, as they are, for their camera's
    // next one: a set can lack the upper cameras, and ft-handreplay --cams's colour cameras run on
    // their own clock (drop_camera ends them when a camera stops being used).
    std::vector<View> live, waiting;
    for (View &v : views_) {
        (images.count(v.cam->name) ? live : waiting).push_back(v);
        (images.count(v.cam->name) ? live : waiting).back().fresh = false;
    }
    // 0. Meta's model leads the hands it holds (set_quest): their crops come from its own points of the step before.
    // LED: the hands with Meta's points this step (step 6 adds the ones it takes over)
    std::set<int> led, quest_ran;
    if (quest_ && quest_lead_) {
        lead_with_quest(images, t_ns, live, led, quest_ran);
        drop_stacked(t_ns, led, live, waiting);
    }

    // In Quest-lead mode without fallback, a hand Quest keeps rejecting is never published.
    // After kQuestThrottleAfter consecutive rejections, pace its CPU MediaPipe+Quest retries to 10 Hz
    // so a resting/occluded or phantom track doesn't burn 60 Hz CPU landmarks indefinitely.
    std::set<int> quest_throttled;
    if (quest_ && quest_lead_ && !quest_fallback_) {
        for (const auto &[id, hand] : hands_) {
            if (!led.count(id) && hand.quest_rejects >= kQuestThrottleAfter &&
                t_ns - hand.quest_retry_ns < kQuestRetryNs)
                quest_throttled.insert(id);
        }
    }

    // 1. hand-over: give hands with too few views a crop in other cameras
    for (auto &[id, hand] : hands_) {
        if (!hand.has_pts || led.count(id) || quest_throttled.count(id)) continue;
        std::set<std::string> have;
        for (View &v : live)
            if (v.hand == id) have.insert(v.cam->name);
        if (int(have.size()) >= max_views_) continue;
        std::vector<std::pair<double, View>> options;
        // a hand missed last step (held): look where it was heading, not where it was
        const V3 ahead = reacquire_s_ > 0 && hand.seen_ns < last_ns_ ? hand.dpalm * std::min((t_ns - hand.seen_ns) / 1e9, 0.15)
                                                                      : V3{0, 0, 0};
        for (auto &[name, cam] : cams_) {
            if (have.count(name) || !images.count(name)) continue;
            V2 uv[21];
            bool front = true;
            for (int k = 0; k < 21; ++k) {
                double z;
                uv[k] = cam->project(hand.pts[k] + ahead, &z);
                front = front && z > 0;
            }
            const V2 centre = (uv[0] + uv[5] + uv[9] + uv[13] + uv[17]) * 0.2;
            if (!front || !inside(*cam, centre)) continue;
            View v{cam, roi_from_points(uv), id, {}, false, 0};
            options.push_back({cam->off_axis(centre), v});
        }
        std::sort(options.begin(), options.end(), [](auto &a, auto &b) { return a.first < b.first; });
        for (size_t k = 0; k < options.size() && int(have.size() + k) < max_views_; ++k) live.push_back(options[k].second);
    }

    // 2. the landmark model on each hand's best views, within budget
    std::map<int, std::vector<View *>> by_hand;
    for (View &v : live)
        if (!led.count(v.hand) && !quest_throttled.count(v.hand)) by_hand[v.hand].push_back(&v);
    std::vector<View *> chosen;
    for (auto &[id, vs] : by_hand) {
        std::sort(vs.begin(), vs.end(), [](View *a, View *b) {
            if (a->has_lm != b->has_lm) return a->has_lm;
            return a->cam->off_axis(a->roi.center) < b->cam->off_axis(b->roi.center);
        });
        for (int k = 0; k < int(vs.size()) && k < max_views_; ++k) chosen.push_back(vs[k]);
    }
    std::stable_sort(chosen.begin(), chosen.end(), [](View *a, View *b) { return a->has_lm > b->has_lm; });
    if (int(chosen.size()) > hand_budget_) {
        // Two older tracks on one hand can spend the whole budget before the
        // newly found other hand gets a turn. Keep stereo ahead of a mono twin.
        if (by_hand.size() > 2) {
            std::set<int> spare;
            for (const auto &[id, h] : hands_) {
                if (!h.has_pts || !by_hand.count(id)) continue;
                for (const auto &[other, o] : hands_) {
                    if (other >= id) break;
                    if (o.has_pts && by_hand.count(other) && same_hand_twice(h, o))
                        spare.insert(h.nviews > o.nviews ? other : id);
                }
            }
            std::stable_partition(chosen.begin(), chosen.end(), [&](View *v) { return v->has_lm && !spare.count(v->hand); });
        }
        for (size_t k = hand_budget_; k < chosen.size(); ++k) note("over-budget %d %s", chosen[k]->hand, chosen[k]->cam->name.c_str());
        chosen.resize(hand_budget_);
    }
    run_landmarks(images, chosen);
    const bool blinding = blind_until_ > t_ns;
    auto blinded = [&](const View &v) {   // a view near where the blinded hand was
        if (!blinding || !v.has_lm) return false;
        if (v.hand == blind_id_) return true;
        if (const auto k = hands_.find(blind_keep_); k != hands_.end()) {
            V3 g[21];
            return v.hand != blind_keep_ && !(single_view(*v.cam, v.lm, 1.0, g) && norm(g[9] - k->second.pts[9]) < 0.08);
        }
        const auto h = hands_.find(v.hand);
        if (h != hands_.end() && h->second.frames >= 2) return false;   // another hand, established
        V3 g[21];
        return single_view(*v.cam, v.lm, 1.0, g) && norm(g[9] - blind_at_) < 0.15;
    };
    for (View *v : chosen)
        if (blinded(*v)) v->lm.presence = 0;
    std::vector<View *> kept;
    for (View *v : chosen) {
        if (misread_guard_ && v->has_lm) {   // see set_misread_guard
            const auto h = hands_.find(v->hand);
            if (h != hands_.end() && h->second.frames >= 5 && std::fabs(v->lm.right - h->second.right_score) > 0.7) {
                ++stats.lost;
                note("misread %d %s right %.2f hand %.2f", v->hand, v->cam->name.c_str(), v->lm.right, h->second.right_score);
                continue;
            }
        }
        if (v->lm.presence >= (v->frames > 0 ? keep_presence_ : min_presence_)) {
            v->roi = v->lm.next_roi();
            ++v->frames;
            kept.push_back(v);
        } else {
            ++(v->frames > 0 ? stats.lost : stats.handoff_miss);
            note("%s %d %s presence %.2f", v->frames > 0 ? "lost" : "miss", v->hand, v->cam->name.c_str(), v->lm.presence);
        }
    }
    for (View &v : live)   // the led hands' views, set from Meta's points (presence 1)
        if (led.count(v.hand) && v.fresh) kept.push_back(&v);
    // the same hand twice in one camera: keep the more confident
    std::sort(kept.begin(), kept.end(), [](View *a, View *b) { return a->lm.presence > b->lm.presence; });
    std::vector<View> next;
    for (View *v : kept) {
        const double size = hand_size(v->lm);
        bool dup = false;
        for (View &o : next) dup = dup || (o.cam == v->cam && same_hand(o.lm, v->lm, size));
        if (!dup) next.push_back(*v), next.back().seen_ns = t_ns;
        else ++stats.dups, note("dup %d %s", v->hand, v->cam->name.c_str());
    }
    // Keep throttled non-led Quest candidates' views alive between 10 Hz retry ticks.
    if (!quest_throttled.empty()) {
        for (View &v : live)
            if (quest_throttled.count(v.hand) && v.has_lm) {
                v.fresh = false;
                next.push_back(v);
            }
    }
    views_ = next;
    for (const View &v : waiting) {
        if (t_ns - v.seen_ns <= kWaitingNs) views_.push_back(v);
        else note("expired %d %s", v.hand, v.cam->name.c_str());
    }

    // 3. search for missing hands
    std::set<int> tracked;
    for (View &v : views_) tracked.insert(v.hand);
    // hands to re-acquire: held ones (not seen now, not yet forgotten) and recently forgotten ones,
    // unless a tracked hand is already there
    std::vector<Lost> targets;
    if (reacquire_s_ > 0) {
        std::vector<V3> at;
        for (auto &[id, h] : hands_)
            if (tracked.count(id) && h.has_pts) at.push_back(h.pts[9]);
        auto taken = [&](V3 p) {
            for (const V3 &q : at)
                if (norm(p - q) < reacquire_clear_) return true;
            return false;
        };
        lost_.erase(std::remove_if(lost_.begin(), lost_.end(),
                                   [&](const Lost &l) { return (t_ns - l.t_ns) / 1e9 > reacquire_s_ || taken(l.palm); }),
                    lost_.end());
        for (auto &[id, h] : hands_)
            if (!tracked.count(id) && h.has_pts && h.frames >= 3 && !taken(h.pts[9]))
                targets.push_back({id, (h.pts[0] + h.pts[5] + h.pts[9] + h.pts[13] + h.pts[17]) * 0.2, h.dpalm, h.seen_ns});
        for (const Lost &l : lost_) targets.push_back(l);
        std::sort(targets.begin(), targets.end(), [](const Lost &a, const Lost &b) { return a.t_ns > b.t_ns; });
    }
    std::vector<HiddenHand::Seen> seen_now;
    for (int id : tracked)
        if (const auto h = hands_.find(id); h != hands_.end() && h->second.has_pts) seen_now.push_back({id, h->second.pts[9]});
    for (auto &[id, h] : hands_)
        if (!tracked.count(id) && h.has_pts && h.frames >= 3) hidden_.lost(h.pts[9], seen_now, t_ns);
    // Two tracks following one wrist still leave a hand to find. Keep the views and
    // histories intact in case the hands separate or the model switches tracks.
    bool search = tracked.size() < 2;
    if (tracked.size() == 2 && seen_now.size() == 2)
        search = same_hand_twice(hands_.at(seen_now[0].id), hands_.at(seen_now[1].id));
    const HiddenHand::Seen *cover = look_behind_ && search ? hidden_.around(seen_now, t_ns) : nullptr;
    const bool rotation_due = (t_ns - search_ns_) / 1e9 >= kSearchInterval - 0.01;
    // Pace fast re-acquire by elapsed time rather than firing every 60 Hz frame for 1.5 s:
    // 30 Hz (0.033 s) for the first 0.25 s catches momentary drops immediately, 12.5 Hz (0.08 s)
    // from 0.25..0.60 s, then normal 5 Hz rotation (with aimed tiles) up to reacquire_s_.
    bool fast_due = false;
    if (reacquire_fast_ && !targets.empty()) {
        const double youngest_age = (t_ns - targets.front().t_ns) / 1e9;
        if (youngest_age < 0.60) {
            const double iv = youngest_age < 0.25 ? 0.033 : 0.08;
            fast_due = (t_ns - reacquire_ns_) / 1e9 >= iv - 0.004;
        }
    }
    const bool due = rotation_due || fast_due;
    if (!search && due && trace_) {
        std::string ids;
        for (int id : tracked) ids += " " + std::to_string(id);
        note("search-blocked tracked%s", ids.c_str());
    }
    const bool det_ready = rounds_ && !rounds_->ready().empty();
    if (search && (due || det_ready)) {
        search_ns_ = rotation_due ? t_ns : search_ns_;
        if (!targets.empty() && due) reacquire_ns_ = t_ns;
        const int budget = tracked.empty() ? search_budget_ : search_budget1_;
        if (cover && rotation_due) {
            targets.push_back({cover->id, cover->palm, {0, 0, 0}, t_ns});
            ++stats.looked_behind;
            note("look-behind %d", cover->id);
        }
        // the detector's cameras: the palms it found there last step, and no CPU tiles there while it works; a
        // search due starts its next round (posted at the end of this step)
        std::vector<std::pair<const Camera *, std::vector<Palm>>> detected;
        std::vector<int> detected_tile;   // the rotation's tile each came from (-1: NPU detector or aimed tile)
        const bool det_on = rounds_ && rounds_->healthy();
        if (rounds_) {
            // a camera that dropped out of this step (its frame missed) keeps its palms for the round, unused
            for (const auto &[name, palms] : rounds_->ready()) {
                const auto c = cams_.find(name);
                if (c != cams_.end() && images.count(name)) {
                    detected.push_back({c->second, palms});
                    detected_tile.push_back(-1);
                }
            }
            stats.det_rounds += int(rounds_->ready().size());
            stats.det_fallbacks += due && !det_on;
            if (due) {
                std::vector<std::string> covered;
                for (auto &[name, cam] : cams_)
                    if (images.count(name) && rounds_->covers(name)) covered.push_back(name);
                rounds_->start(covered);
            }
        }
        auto by_detector = [&](const Camera *c) { return det_on && rounds_->covers(c->name); };
        std::vector<Tile *> picked;
        // first, tiles on where lost hands should be now
        std::vector<Tile> aimed;
        aimed.reserve(size_t(reacquire_tiles_));
        for (const Lost &l : targets) {
            const double age = (t_ns - l.t_ns) / 1e9;
            const V3 p = l.palm + l.vel * std::min(age, 0.25);
            std::vector<std::pair<double, const Camera *>> cams;
            for (auto &[name, cam] : cams_) {
                if (!images.count(name) || by_detector(cam)) continue;
                double z;
                const V2 uv = cam->project(p, &z);
                const double m = 0.03;
                if (z <= 0 || uv[0] < m * cam->width || uv[0] > (1 - m) * cam->width || uv[1] < m * cam->height ||
                    uv[1] > (1 - m) * cam->height)
                    continue;
                cams.push_back({cam->off_axis(uv), cam});
            }
            std::sort(cams.begin(), cams.end());
            for (auto &[off, cam] : cams) {
                if (int(aimed.size()) >= reacquire_tiles_) break;
                const V2 uv = cam->project(p, nullptr);
                const double dist = std::max(0.1, norm(p - cam->origin)), full = std::max(cam->width, cam->height);
                const double hand_px = cam->fx * 0.2 / dist;   // a hand's length, roughly, near the centre
                const double size = std::clamp(hand_px * 2.5 * (1 + 1.5 * age), 0.25 * full, 0.65 * full);
                aimed.push_back(Tile{cam, uv, size, tile_rotation(*cam, p), 0, 0});
            }
            if (int(aimed.size()) >= reacquire_tiles_) break;
        }
        for (Tile &t : aimed) picked.push_back(&t);
        // aimed tiles share the budget, but the rotation keeps at least one tile (unless it's not due:
        // with every_step, aimed tiles go up between the rotation's rounds)
        // (with the detector on, one tile: the cameras it doesn't cover hold under 1% of hands)
        const int rotation = !rotation_due ? 0 : det_on ? 1 : std::max(1, budget - int(aimed.size()));
        if (tile_learning_ && tile_stats_.size() != tiles_.size()) tile_stats_.assign(tiles_.size(), {});
        if (rotation_due) {
            // each tile's credit grows by its weight; with tile learning, more where hands turn up
            double mean = 0;
            if (tile_learning_) {
                double tries = 0, finds = 0;
                for (const profile::TileStat &s : tile_stats_) tries += s.tries, finds += s.finds;
                mean = tries > 0 ? finds / tries : 0;
            }
            for (size_t i = 0; i < tiles_.size(); ++i) {
                Tile &t = tiles_[i];
                if (images.count(t.cam->name) && !by_detector(t.cam))
                    t.credit += t.weight * (tile_learning_ ? profile::tile_boost(tile_stats_[i], mean) : 1.0);
            }
        }
        // Motion-prioritized rotation: score all eligible tiles with cheap 4x4 block means (~1.7 us total),
        // jump straight to tiles with local unmasked motion above camera-wide head pan, and pace quiet
        // background sweeps down to 1 tile every 0.45-0.60 s when no new hand motion is present.
        struct CandTile {
            Tile *t;
            std::array<uint8_t, 16> blk;
            int mean = 0;
            int max_diff = 0;
            int unmasked = 0;
            bool uninit = false;
            bool overdue = false;
            bool local_moved = false;
        };
        std::vector<std::array<uint8_t, 16>> picked_blks(picked.size());
        std::vector<int> picked_means(picked.size(), 0);
        if (rotation > 0) {
            std::vector<CandTile> cand;
            cand.reserve(tiles_.size());
            std::map<const Camera *, std::vector<int>> cam_diffs;
            bool any_uninit = false;
            int overall_max_diff = 0;
            for (Tile &t : tiles_) {
                if (!images.count(t.cam->name) || by_detector(t.cam) ||
                    std::find(picked.begin(), picked.end(), &t) != picked.end())
                    continue;
                CandTile c;
                c.t = &t;
                const Image &im = images.at(t.cam->name);
                int x0 = 0, y0 = 0, sx = 1, sy = 1;
                c.mean = sample_tile_blocks(im, t.center, t.size, c.blk.data(), x0, y0, sx, sy);
                if (!t.has_blk) {
                    const double full = std::max(t.cam->width, t.cam->height);
                    if (is_slam(*t.cam) && t.size >= 0.60 * full) {
                        c.uninit = true;
                        any_uninit = true;
                    } else {
                        // Seed fine/upper tiles from the first frame so startup sweeps the 10 covering
                        // side-camera tiles in <0.8 s, then relies on local motion + periodic refresh.
                        std::memcpy(t.blk, c.blk.data(), 16);
                        t.blk_mean = c.mean;
                        t.blk_ns = t_ns - kTileRefreshNs / 2;
                        t.has_blk = true;
                    }
                } else {
                    c.overdue = t_ns - t.blk_ns >= kTileRefreshNs;
                    bool masked[4][4] = {};
                    for (const View &v : views_) {
                        if (v.cam != t.cam) continue;
                        const double r = 0.625 * v.roi.size;   // ROI + finger/wrist margin
                        const double vx0 = v.roi.center[0] - r, vx1 = v.roi.center[0] + r;
                        const double vy0 = v.roi.center[1] - r, vy1 = v.roi.center[1] + r;
                        for (int by = 0; by < 4; ++by) {
                            const double b0y = y0 + by * (sy * 0.25), b1y = b0y + sy * 0.25;
                            if (b1y < vy0 || b0y > vy1) continue;
                            for (int bx = 0; bx < 4; ++bx) {
                                const double b0x = x0 + bx * (sx * 0.25), b1x = b0x + sx * 0.25;
                                if (b1x >= vx0 && b0x <= vx1) masked[by][bx] = true;
                            }
                        }
                    }
                    const int dm = c.mean - t.blk_mean;
                    for (int by = 0; by < 4; ++by)
                        for (int bx = 0; bx < 4; ++bx) {
                            if (masked[by][bx]) continue;
                            ++c.unmasked;
                            const int idx = by * 4 + bx;
                            const int d = std::abs(int(c.blk[size_t(idx)]) - int(t.blk[idx]) - dm);
                            if (d > c.max_diff) c.max_diff = d;
                        }
                    if (c.unmasked > 0) {
                        cam_diffs[t.cam].push_back(c.max_diff);
                        if (c.max_diff > overall_max_diff) overall_max_diff = c.max_diff;
                    }
                }
                cand.push_back(c);
            }
            std::map<const Camera *, int> cam_med;
            for (auto &[cam, ds] : cam_diffs) {
                if (ds.size() >= 3) {
                    std::nth_element(ds.begin(), ds.begin() + ds.size() / 2, ds.end());
                    cam_med[cam] = ds[ds.size() / 2];
                }
            }
            int n_local = 0;
            for (CandTile &c : cand) {
                if (!c.uninit && c.unmasked > 0) {
                    const int med = cam_med.count(c.t->cam) ? cam_med[c.t->cam] : 0;
                    if (c.max_diff >= kTileLocalMin && c.max_diff >= med + kTileLocalExcess) {
                        c.local_moved = true;
                        ++n_local;
                    }
                }
            }
            const bool active = blinding || !targets.empty() || cover || any_uninit || n_local > 0;
            int want = 0;
            if (active) {
                if (blinding || !targets.empty() || cover || any_uninit)
                    want = rotation;
                else
                    want = std::min(rotation, n_local);
            } else {
                const int64_t quiet_iv = overall_max_diff < kTileStaticMax ? kQuietStaticNs : kQuietDriftNs;
                if (t_ns - quiet_search_ns_ >= quiet_iv) {
                    want = 1;
                    quiet_search_ns_ = t_ns;
                }
            }
            if (want > 0 && !cand.empty()) {
                std::stable_sort(cand.begin(), cand.end(), [](const CandTile &a, const CandTile &b) {
                    if (a.local_moved != b.local_moved) return a.local_moved;
                    if (a.local_moved) return a.max_diff * a.t->weight > b.max_diff * b.t->weight;
                    if (a.uninit != b.uninit) return a.uninit;
                    if (a.overdue != b.overdue) return a.overdue;
                    return a.t->credit > b.t->credit;
                });
                for (size_t i = 0; i < cand.size() && int(i) < want; ++i) {
                    Tile *t = cand[i].t;
                    t->credit = 0;
                    picked.push_back(t);
                    picked_blks.push_back(cand[i].blk);
                    picked_means.push_back(cand[i].mean);
                    if (tile_learning_) {
                        bool occupied = false;
                        for (const View &v : views_)
                            occupied = occupied || (v.cam == t->cam && std::fabs(v.roi.center[0] - t->center[0]) < t->size / 2 &&
                                                    std::fabs(v.roi.center[1] - t->center[1]) < t->size / 2);
                        if (!occupied) tile_stats_[size_t(t - tiles_.data())].tries += 1;
                    }
                }
            }
        }
        if (!picked.empty() || !detected.empty()) {
            if (!picked.empty()) {
                const auto t0 = std::chrono::steady_clock::now();
                std::vector<std::vector<Palm>> found(picked.size());
                std::vector<std::function<void()>> jobs;
                for (size_t i = 0; i < picked.size(); ++i) {
                    Tile *t = picked[i];
                    const Image &img = images.at(t->cam->name);
                    jobs.push_back([this, t, &img, &found, i] { found[i] = nets_.palms(img, t->center, t->size, t->rotation); });
                }
                pool_.run(jobs);
                stats.palm_calls += int(picked.size());
                stats.palm_ms += ms_since(t0);
                ++stats.palm_batches;
                for (size_t i = 0; i < picked.size(); ++i) {
                    Tile *t = picked[i];
                    const bool is_rot = t >= tiles_.data() && t < tiles_.data() + tiles_.size();
                    if (is_rot && !blinding) {
                        std::memcpy(t->blk, picked_blks[i].data(), 16);
                        t->blk_mean = picked_means[i];
                        t->blk_ns = t_ns;
                        t->has_blk = true;
                    }
                    detected.push_back({t->cam, std::move(found[i])});
                    detected_tile.push_back(is_rot ? int(t - tiles_.data()) : -1);
                }
            }
            std::vector<View> fresh;
            std::vector<int> fresh_tile;   // the rotation's tile each came from (-1: NPU detector or aimed tile)
            std::string tl;
            if (trace_) {
                for (Tile *t : picked)
                    tl += " " + t->cam->name + "#" +
                          (t >= tiles_.data() && t < tiles_.data() + tiles_.size() ? std::to_string(t - tiles_.data()) : std::string("aim"));
                for (size_t i = 0; i + picked.size() < detected.size(); ++i) tl += " " + detected[i].first->name + "#det";
            }
            int nfound = 0, nnear = 0;
            for (size_t di = 0; di < detected.size(); ++di) {
                const auto &[cam, palms] = detected[di];
                for (const Palm &p : palms) {
                    const Roi roi = p.roi();
                    bool near = false;
                    for (auto *list : {&views_, &fresh})
                        for (View &v : *list)
                            near = near || (v.cam == cam && norm(v.roi.center - roi.center) < near_frac_ * roi.size);
                    ++nfound, nnear += near;
                    if (!near) {
                        fresh.push_back({cam, roi, 0, {}, false, 0});
                        fresh_tile.push_back(detected_tile[di]);
                    }
                }
            }
            note("search tracked %zu tiles%s palms %d near-tracked %d", tracked.size(), tl.c_str(), nfound, nnear);
            std::vector<View *> ptrs;
            for (View &v : fresh) ptrs.push_back(&v);
            run_landmarks(images, ptrs);
            for (View &v : fresh)
                if (blinded(v)) v.lm.presence = 0;
            std::vector<bool> tile_found(tiles_.size(), false);   // a tile finds one hand a search at most
            for (size_t fi = 0; fi < fresh.size(); ++fi) {
                View &v = fresh[fi];
                // a palm crop on a hand already tracked in this camera (with set_near under 0.5, palms
                // right beside a tracked hand get tried). Stricter than same_hand: a hand beside it has its
                // palm about half a hand length away.
                bool dup = false;
                for (const View &o : views_) {
                    if (o.cam != v.cam || !o.has_lm) continue;
                    double d = 0;
                    for (int k = 0; k < 21; ++k) d += norm(o.lm.pts[k] - v.lm.pts[k]) / 21;
                    dup = dup || d < 0.25 * hand_size(v.lm) || norm(palm_centre(o.lm) - palm_centre(v.lm)) < 0.25 * hand_size(v.lm);
                }
                if (dup && v.lm.presence >= min_presence_) {
                    note("palm %s at %.0f %.0f on a tracked hand", v.cam->name.c_str(), v.roi.center[0], v.roi.center[1]);
                    continue;
                }
                note("palm %s at %.0f %.0f size %.0f presence %.2f right %.2f %s", v.cam->name.c_str(), v.roi.center[0],
                     v.roi.center[1], v.roi.size, v.lm.presence, v.lm.right, v.lm.presence >= min_presence_ ? "kept" : "rejected");
                if (v.lm.presence >= min_presence_) {
                    v.roi = v.lm.next_roi();
                    v.frames = 1;
                    v.seen_ns = t_ns;
                    views_.push_back(v);
                    if (tile_learning_ && fresh_tile[fi] >= 0 && !tile_found[size_t(fresh_tile[fi])]) {
                        tile_found[size_t(fresh_tile[fi])] = true;
                        profile::TileStat &s = tile_stats_[size_t(fresh_tile[fi])];
                        s.finds += 1;
                        s.tries = std::max(s.tries, s.finds);   // found beside a tracked hand: that try wasn't counted
                    }
                }
            }
        }
    }

    // 4. give new views a hand: the nearest existing hand in 3D, else a new one
    for (View &v : views_) {
        if (v.hand > 0 && hands_.count(v.hand)) continue;
        V3 guess[21];
        const bool have_guess = single_view(*v.cam, v.lm, start_scale(), guess);
        int best = 0;
        double dist = 0.12;
        for (auto &[id, h] : hands_) {
            if (!h.has_pts) continue;
            bool same_cam = false;
            for (View &o : views_) same_cam = same_cam || (o.hand == id && o.cam == v.cam);
            if (same_cam) continue;
            const double d = have_guess ? norm(h.pts[9] - guess[9]) : 1e9;
            if (d < dist) best = id, dist = d;
        }
        if (!best) {
            best = next_id_++;
            hands_[best].id = best;
            hands_[best].scale = start_scale();
            ++stats.created;
            note("new %d %s", best, v.cam->name.c_str());
        } else {
            note("joins %d %s at %.3f m", best, v.cam->name.c_str(), dist);
        }
        v.hand = best;
    }

    // 5. which views in different cameras are the same hand
    associate();

    // 6. 3D for every hand seen now (the led ones have Meta's); forget hands not seen for a while
    std::vector<Hand *> seen;
    for (auto it = hands_.begin(); it != hands_.end();) {
        Hand &h = it->second;
        std::vector<View *> vs;
        for (View &v : views_)
            if (v.hand == h.id) vs.push_back(&v);
        if (led.count(h.id) || (!vs.empty() && hand_3d(h, vs, t_ns))) {
            seen.push_back(&h);
            ++it;
        } else if (quest_throttled.count(h.id)) {
            ++it;   // waiting for its next 10 Hz retry tick
        } else if (t_ns - h.seen_ns > (h.frames >= 30 ? int64_t(hold_s_ * 1e9) : 300'000'000)) {
            note("forget %d after %d frames", h.id, h.frames);
            if (reacquire_s_ > 0 && h.has_pts && h.frames >= 3)
                lost_.push_back({h.id, (h.pts[0] + h.pts[5] + h.pts[9] + h.pts[13] + h.pts[17]) * 0.2, h.dpalm, h.seen_ns});
            it = hands_.erase(it);
            ++stats.forgotten;
        } else {
            ++it;
        }
    }
    // Meta's model on the hands it didn't lead this step, all in one run (one NPU request): where it's sure, its
    // points replace the triangulated ones, and it leads the hand from the next step
    if (quest_) {
        std::vector<QuestHands::Hand> batch;
        for (Hand *h : seen)
            if (!led.count(h->id) && !quest_ran.count(h->id) && !quest_throttled.count(h->id)) {
                batch.push_back({h->id, h->right(), {}, false});
                // kept as the model's filter starts afresh on it, unless the hand is back after a gap (as
                // Tracker::smooth would start over)
                if (t_ns - h->smooth_ns <= kSmoothGapNs) batch.back().palm_vel = h->dpalm;
                std::copy(h->pts, h->pts + 21, batch.back().pts);
            }
        if (!batch.empty()) quest_->run(batch, images, cams_, t_ns);
        std::set<int> drop_ghosts;
        for (const QuestHands::Hand &q : batch) {
            Hand &h = hands_[q.id];
            if (q.sure) {
                std::copy(q.pts, q.pts + 21, h.pts), led.insert(q.id);
                h.quest_rejects = 0;
                h.quest_absent = 0;
                h.quest_ever_led = true;
                if (q.smoothed) take_quest_smooth(h, q.smooth, q.palm_vel);
            } else {
                ++h.quest_rejects;
                h.quest_absent = q.exists ? 0 : h.quest_absent + 1;
                h.quest_retry_ns = t_ns;
                if (quest_lead_ && !quest_fallback_ && !h.quest_ever_led && h.quest_absent >= kQuestDropAbsent)
                    drop_ghosts.insert(q.id);
            }
        }
        if (!drop_ghosts.empty()) {
            seen.erase(std::remove_if(seen.begin(), seen.end(), [&](Hand *h) { return drop_ghosts.count(h->id) > 0; }), seen.end());
            views_.erase(std::remove_if(views_.begin(), views_.end(), [&](const View &v) { return drop_ghosts.count(v.hand) > 0; }),
                         views_.end());
            for (int id : drop_ghosts) {
                note("quest-drop-ghost %d", id);
                hands_.erase(id);
                ++stats.forgotten;
            }
        }
    }
    std::vector<const Hand *> out;
    for (Hand *hp : seen) {
        Hand &h = *hp;
        const V3 palm = (h.pts[0] + h.pts[5] + h.pts[9] + h.pts[13] + h.pts[17]) * 0.2;
        if (h.last_ns && t_ns > h.last_ns)
            h.speed += 0.5 * (std::min(norm(palm - h.last_palm) / ((t_ns - h.last_ns) / 1e9), 5.0) - h.speed);
        h.last_ns = t_ns, h.last_palm = palm, h.seen_ns = t_ns;
        ++h.frames;
        smooth(h, t_ns);
        out.push_back(&h);
    }
    for (auto &[id, h] : hands_) h.side = -1;
    // Twins must keep their own side through fitting. Both go to PubGate, even the one
    // that published() will hide, so a handover doesn't reset stereo confirmation.
    if (pair_sides_ && out.size() == 2 && !same_hand_twice(*out[0], *out[1])) {
        Hand &a = hands_[out[0]->id], &b = hands_[out[1]->id];
        // > 0: a is the right hand. Evidence first; which wrist is further right only tips a close call.
        const double e = a.side_evidence - b.side_evidence + 3.0 * std::clamp((a.pts[0][0] - b.pts[0][0]) / 0.15, -1.0, 1.0);
        if (a.right() == b.right()) note("pair-sides %d %d both %s -> %d is right", a.id, b.id, a.right() ? "R" : "L", e > 0 ? a.id : b.id);
        a.side = e > 0, b.side = e <= 0;
    }
    // the skeleton fit, after the pairing so it fits the side that's published. Not on Meta's points (LED): they
    // are its own skeleton's already, and Frametop's bone lengths and thumb limits shrank the hand and bent the
    // thumb (headset test, 2026-12-06)
    for (const Hand *p : out) {
        Hand &h = hands_[p->id];
        if (skeleton_on_ && !led.count(h.id) && !(quest_lead_ && !quest_fallback_))
            skel_.update(h.fit, observation(h, t_ns));
        else if (led.count(h.id))
            pointsfit::fill(h.smooth, h.right() ? 1 : -1, t_ns, h.fit);   // its own skeleton, as a record
        else
            h.fit.valid = false;
    }
    // views split off by a failed triangulation start over as new hands next frame, unless they
    // were this hand misread (-2, the misread guard: dropped)
    const size_t before = views_.size();
    views_.erase(std::remove_if(views_.begin(), views_.end(), [](const View &v) { return v.hand == -2; }), views_.end());
    stats.lost += int(before - views_.size());
    for (View &v : views_)
        if (v.hand <= 0) {
            v.hand = next_id_++;
            hands_[v.hand].id = v.hand;
            hands_[v.hand].scale = start_scale();
            ++stats.created;
            note("new %d %s (split off)", v.hand, v.cam->name.c_str());
        }
    // the detector's next camera, after this step's other NPU requests
    if (rounds_) {
        rounds_->end_step(images);
        stats.det_ms += rounds_->blocked_ms - det_blocked;
    }
    quest_led_ = std::move(led);   // for published()
    last_ns_ = t_ns;
    stats.step_ms += ms_since(t_step);
    return out;
}

std::vector<const Hand *> Tracker::published(const std::vector<const Hand *> &hands) {
    std::vector<const Hand *> out;
    for (const Hand *h : hands) {
        if (publish_hand(quest_lead_, quest_led_.count(h->id) > 0, quest_fallback_)) {
            if (const int drop = add_distinct_hand(out, h)) {
                ++stats.twins;
                note("twin %d", drop);
            }
        } else {
            ++stats.held_back;
            note("quest-held-back %d", h->id);
        }
    }
    return out;
}

std::vector<Seen> Tracker::views_now() const {
    std::vector<Seen> out;
    for (const View &v : views_)
        if (v.fresh) out.push_back({v.cam->name, v.hand, v.roi, v.lm, {}});
    return out;
}

void Tracker::exchange(const std::string &a, const std::string &b) {
    if (!cams_.count(a) || !cams_.count(b)) return;
    const Camera *ca = cams_[a], *cb = cams_[b];
    for (View &v : views_) v.cam = v.cam == ca ? cb : v.cam == cb ? ca : v.cam;
    for (auto &[id, h] : hands_) h.has_pts = false, h.frames = 0, h.residual = -1, h.fit.valid = false;
    for (Tile &t : tiles_) t.has_blk = false;
    quiet_search_ns_ = 0;
}

void Tracker::drop_camera(const std::string &name) {
    views_.erase(std::remove_if(views_.begin(), views_.end(), [&](const View &v) { return v.cam->name == name; }),
                 views_.end());
}

std::vector<Seen> Tracker::exhaustive(const std::map<std::string, Image> &images) {
    std::vector<Tile *> tiles;
    for (Tile &t : tiles_)
        if (images.count(t.cam->name)) tiles.push_back(&t);
    std::vector<std::vector<Palm>> found(tiles.size());
    std::vector<std::function<void()>> jobs;
    for (size_t i = 0; i < tiles.size(); ++i)
        jobs.push_back([this, &tiles, &images, &found, i] {
            const Tile *t = tiles[i];
            found[i] = nets_.palms(images.at(t->cam->name), t->center, t->size, t->rotation);
        });
    pool_.run(jobs);
    // one crop per palm: tiles overlap, so the same palm turns up several times
    std::vector<std::pair<double, View>> palms;
    for (size_t i = 0; i < tiles.size(); ++i)
        for (const Palm &p : found[i]) {
            View v{tiles[i]->cam, p.roi(), 0, {}, false, 0};
            v.frames = int(tiles[i] - tiles_.data());   // the tile, carried in frames (unused here)
            palms.push_back({p.score, v});
        }
    std::sort(palms.begin(), palms.end(), [](auto &a, auto &b) { return a.first > b.first; });
    std::vector<View> crops;
    for (auto &[score, v] : palms) {
        bool near = false;
        for (View &o : crops) near = near || (o.cam == v.cam && norm(o.roi.center - v.roi.center) < 0.5 * v.roi.size);
        if (!near) crops.push_back(v);
    }
    std::vector<View *> ptrs;
    for (View &v : crops) ptrs.push_back(&v);
    run_landmarks(images, ptrs);
    std::sort(crops.begin(), crops.end(), [](const View &a, const View &b) { return a.lm.presence > b.lm.presence; });
    std::vector<Seen> out;
    for (View &v : crops) {
        if (v.lm.presence < min_presence_) continue;
        bool dup = false;
        for (const Seen &o : out)
            dup = dup || (o.cam == v.cam->name && norm(palm_centre(o.lm) - palm_centre(v.lm)) < 0.5 * hand_size(v.lm));
        if (dup) continue;
        V3 pts[21];
        Seen s{v.cam->name, 0, v.roi, v.lm, {}};
        s.tile = v.frames;
        if (single_view(*v.cam, v.lm, 1.0, pts)) s.wrist = pts[0];
        out.push_back(s);
    }
    return out;
}

void Tracker::smooth(Hand &h, int64_t t_ns) {
    const double dt = (t_ns - h.smooth_ns) / 1e9;
    h.smooth_ns = t_ns;
    if (h.quest_smoothed) {   // Meta's model led it, and its own filter smoothed it (track/questfilter.h)
        h.quest_smoothed = false;
        return;
    }
    if (h.frames <= 1 || dt <= 0 || dt * 1e9 > kSmoothGapNs) {   // new, or back after a gap: start over
        std::copy(h.pts, h.pts + 21, h.smooth);
        h.dpalm = {0, 0, 0};
        return;
    }
    handsmooth::step(h.smooth, h.dpalm, h.pts, dt);
}
