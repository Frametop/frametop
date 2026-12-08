// "mediapipe" backend: MediaPipe palm detection + 21 landmarks in every tracking camera, fused into 3D hands in the
// head frame (one camera: metric hand shape placed along the rays; two or more: triangulated). Ported from UmeFrame.
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <future>
#include <memory>

#include "backends/backend.h"
#include "backends/mediapipe/hand_fusion.h"
#include "backends/mediapipe/meta_det.h"
#include "backends/mediapipe/mp_hands.h"
#include "common/png_writer.h"
#include "gestures/one_euro.h"

namespace fht {

namespace {

using namespace mediapipe;
using Clock = std::chrono::steady_clock;

struct Track {
    bool active = false;
    bool seeded = false;  // placed from the 3D hand seen by other cameras; confirm with the landmark model
    HandRect rect;
    HandLandmarks lm;
};

struct Cam {
    int index = -1;  // rig index
    std::string name;
    KB4 kb4;
    Pose head_from_camera;
    HandModels models;
    MetaDetector meta;           // Meta's hand detector, when its model is installed (else the palm detector)
    MetaDetector::Feed feed;
    Track tracks[2];
    int turn = 0;
    std::array<int, 4> turn_order{0, 1, 2, 3};  // head-up first, then +/-90 deg, then upside-down
    uint64_t frames = 0;
    // stats since the last log line
    double detect_ms = 0, landmark_ms = 0;
    int detect_runs = 0, landmark_runs = 0, seeds = 0;
    bool search = true;  // runs the palm finder (else only follows hands found by other cameras)
    // This frame's finds from the shared detector pass (all searching cameras in one run of Meta's detector).
    bool batched = false;
    std::vector<MetaDetector::Found> batch_finds;
    // Finds the landmark model said weren't hands, remembered while the head stays put (Meta's false-positive
    // memory): the same spot isn't checked again every search.
    struct FalseFind {
        HandRect r;
        Vec3 head;
        Clock::time_point at;
    };
    std::vector<FalseFind> false_finds;
    int false_skipped = 0;
};

class MediaPipeBackend : public Backend {
public:
    std::string name() const override { return "mediapipe"; }

    bool init(const CameraRig& rig, const Config& cfg, std::string& error) override {
        std::string dir = cfg.get_path("mediapipe_models", "~/.local/share/frame-hand-tracking/models/mediapipe");
        int threads = cfg.get_int("mediapipe_threads_per_camera", 1);
        bool lite = cfg.get_string("mediapipe_model", "lite") != "full";
        std::string search = cfg.get_string("mediapipe_search_cameras", "slam_left,slam_right");
        detect_per_frame_ = std::max(1, cfg.get_int("mediapipe_detect_cameras_per_frame", 1));
        min_palm_ = static_cast<float>(cfg.get_double("mediapipe_min_palm", 0.25));
        min_presence_ = static_cast<float>(cfg.get_double("mediapipe_min_presence", 0.5));
        keep_presence_ = static_cast<float>(cfg.get_double("mediapipe_keep_presence", 0.4));
        detect_every_ = std::max(1, cfg.get_int("mediapipe_detect_every_n_when_tracking", 3));
        stateless_ = cfg.get_bool("mediapipe_stateless_finder", false);
        idle_after_s_ = cfg.get_double("idle_search_after_s", 5);
        idle_search_ms_ = cfg.get_double("idle_search_ms", 200);
        std::string only = cfg.get_string("mediapipe_cameras", "all");
        debug_dir_ = cfg.get_path("mediapipe_debug_dir", "");
        debug_every_s_ = cfg.get_double("mediapipe_debug_every_s", 3.0);
        // Finding new hands: MediaPipe's palm detector, plus Meta's hand detector (DET_V81) if its model is installed.
        // On the recording the two together found 59% of hands vs 50% for the palm detector alone (Meta's finds
        // alone: 28%, because it gives no hand direction). The landmark model confirms and places each find.
        std::string root = cfg.get_path("models_dir", "~/.local/share/frame-hand-tracking/models");
        std::string meta_path = cfg.get_path("mediapipe_meta_detector_model", root + "/umetrack/det_v81_int8.onnx");
        std::string finder = cfg.get_string("mediapipe_hand_finder", "auto");  // auto (both) | meta | palm
        bool use_meta = finder != "palm" && access(meta_path.c_str(), R_OK) == 0;
        if (finder == "meta" && !use_meta)
            std::fprintf(stderr, "fht-trackerd: mediapipe: mediapipe_hand_finder = meta but %s isn't there; using the palm detector\n",
                         meta_path.c_str());
        min_meta_ = static_cast<float>(cfg.get_double("mediapipe_meta_detector_min_score", 0.6));  // Meta's own cut
        // All searching cameras in one pass of Meta's detector (it has 4 camera slots; a pass costs the same with one
        // camera or several). Recording: 76% of visible hands found per pass vs 67% / 46% for slam_left / slam_right
        // alone. 0 = one camera per pass, in turn.
        meta_batch_ = cfg.get_bool("mediapipe_meta_detector_batch", true);
        // Remember finds that turned out not to be hands for this long while the head stays within 5 cm (0 = off).
        // Off by default since 2026-11-26: it kept skipping a real hand that one check had rejected, so a lost hand
        // was slow to come back (Minty). A new key, so configs copied from older examples (which set
        // mediapipe_false_find_memory_s = 5) get it off too; the old key is read and ignored.
        false_find_s_ = cfg.get_double("mediapipe_false_find_s", 0.0);
        if (cfg.has("mediapipe_false_find_memory_s") && !cfg.has("mediapipe_false_find_s") &&
            cfg.get_double("mediapipe_false_find_memory_s", 0) > 0)
            std::fprintf(stderr, "fht-trackerd: mediapipe: mediapipe_false_find_memory_s is no longer used (the "
                                 "false-find memory is off by default; mediapipe_false_find_s turns it on)\n");
        int meta_cams = 0;
        for (size_t i = 0; i < rig.cameras.size(); ++i) {
            const CameraCalibration& c = rig.cameras[i];
            if (!c.calibrated) continue;
            if (only != "all" && only.find(c.name) == std::string::npos) continue;
            auto cam = std::make_unique<Cam>();
            cam->index = static_cast<int>(i);
            cam->name = c.name;
            cam->kb4 = c.kb4;
            cam->head_from_camera = c.head_from_camera;
            cam->search = search == "all" || search.find(c.name) != std::string::npos;
            // Prioritize quarter-turns matching HMD-up in this camera's image (detector -v maps to (+sin, -cos)).
            {
                Vec3 up_cam = rotate(inverse(c.head_from_camera).orientation, {0, 1, 0});
                std::array<std::pair<float, int>, 4> scored = {{
                    {-up_cam.y, 0},
                    {up_cam.x, 1},
                    {up_cam.y, 2},
                    {-up_cam.x, 3},
                }};
                std::stable_sort(scored.begin(), scored.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
                for (int t = 0; t < 4; ++t) cam->turn_order[t] = scored[t].second;
            }
            if (!cam->models.load(dir, lite, threads, error)) {
                error += " (models are installed into " + dir + ")";
                return false;
            }
            if (cam->search && use_meta) {
                std::string e;
                if (cam->meta.load(meta_path, threads, e)) {
                    cam->feed = MetaDetector::feed_for(c.name);
                    ++meta_cams;
                } else {
                    std::fprintf(stderr, "fht-trackerd: mediapipe: Meta's hand detector didn't load (%s); %s uses the palm detector\n",
                                 e.c_str(), c.name.c_str());
                }
            }
            cams_.push_back(std::move(cam));
        }
        if (cams_.empty()) {
            error = "no calibrated cameras";
            return false;
        }
        if (!debug_dir_.empty()) mkdir(debug_dir_.c_str(), 0755);
        // Set by the UmeTrack backend when it runs Meta's tracking model: Meta's finds go straight to it as guessed
        // hands (no landmark check here), as in Meta's own runtime; its hand-existence score is the check.
        meta_direct_ = meta_cams && cfg.get_bool("mediapipe_meta_direct", false);
        meta_only_ = meta_cams && (finder == "meta" || meta_direct_);
        std::fprintf(stderr, "fht-trackerd: mediapipe: new hands found by %s\n",
                     !meta_cams ? "the MediaPipe palm detector"
                     : meta_direct_ ? "Meta's hand detector (DET_V81), straight to Meta's tracking model"
                     : meta_only_ ? "Meta's hand detector (DET_V81) only"
                                  : "the MediaPipe palm detector plus Meta's hand detector (DET_V81)");
        last_log_ = last_debug_ = Clock::now();
        return true;
    }

    BackendOutput process(const BackendInput& in) override {
        // When used purely as UmeTrack's sparse new-hand finder, clear stale per-camera tracks so
        // every search pass starts with both slots free and never wastes landmarks on old boxes.
        if (stateless_) {
            for (auto& c : cams_) c->tracks[0].active = c->tracks[1].active = false;
            last_seen_ns_[0] = last_seen_ns_[1] = 0;
        }
        // The palm detector is the expensive part (~30 ms on the Frame): give it to at most a few cameras per frame,
        // in turn, and only to cameras that aren't already following two hands.
        std::vector<bool> may_detect(cams_.size(), false);
        // Idle (power): no hand for idle_search_after_s -> look only every idle_search_ms.
        bool searching_now = true;
        {
            auto now = Clock::now();
            bool any = false;
            for (auto& c : cams_) any = any || c->tracks[0].active || c->tracks[1].active;
            if (any) last_hand_ = now;
            bool idle = !any && idle_search_ms_ > 0 &&
                        std::chrono::duration<double>(now - last_hand_).count() > idle_after_s_;
            if (idle != idle_logged_) {
                idle_logged_ = idle;
                if (idle) std::fprintf(stderr, "fht-trackerd: mediapipe: no hands for %.0f s: searching every %.0f ms (idle)\n",
                                       idle_after_s_, idle_search_ms_);
            }
            if (idle) {
                searching_now = std::chrono::duration<double, std::milli>(now - last_idle_search_).count() >= idle_search_ms_;
                if (searching_now) last_idle_search_ = now;
            }
        }
        for (int n = 0, tries = 0; searching_now && n < detect_per_frame_ && tries < static_cast<int>(cams_.size()); ++tries) {
            size_t k = next_detect_++ % cams_.size();
            if (!cams_[k]->search) continue;  // e.g. the upper cameras: they only follow hands handed to them
            if (cams_[k]->tracks[0].active && cams_[k]->tracks[1].active) continue;
            may_detect[k] = true;
            ++n;
        }
        head_ok_ = in.head_valid;
        head_pos_ = in.head.position;
        // One shared pass of Meta's detector for every camera that would look for hands now (Meta-only finding).
        batch_now_ = meta_batch_ && meta_only_ && searching_now;
        for (auto& c : cams_) c->batched = false;
        if (batch_now_) {
            std::vector<MetaDetector::View> views;
            std::vector<Image> imgs(cams_.size());
            std::vector<size_t> who;
            bool slot_used[4] = {};
            size_t start = next_detect_++;
            for (size_t n = 0; n < cams_.size(); ++n) {
                size_t k = (start + n) % cams_.size();  // a camera that lost a shared slot goes first next time
                Cam& cam = *cams_[k];
                if (!cam.search || !cam.meta.loaded()) continue;
                int active = cam.tracks[0].active + cam.tracks[1].active;
                if (active == 2 || (active == 1 && (cam.frames + 1) % detect_every_ != 0)) continue;
                int slot = std::clamp(cam.feed.slot, 0, 3);
                if (slot_used[slot]) continue;
                const CameraFrame* f = nullptr;
                for (auto& fr : in.frames)
                    if (fr.camera_index == cam.index) f = &fr;
                if (!f) continue;
                slot_used[slot] = true;
                imgs[k] = Image{f->data, f->width, f->height, f->stride};
                views.push_back({&imgs[k], cam.feed});
                who.push_back(k);
            }
            if (!views.empty()) {
                MetaDetector& det = cams_[who[0]]->meta;
                auto res = det.find_multi(views, min_meta_);
                for (size_t n = 0; n < who.size(); ++n) {
                    Cam& cam = *cams_[who[n]];
                    cam.batched = true;
                    cam.batch_finds = res[n];
                    cam.detect_ms += det.last_ms;
                }
            }
        }
        std::vector<std::future<void>> jobs;
        std::vector<std::vector<CameraHand>> per_cam(cams_.size());
        for (size_t k = 0; k < cams_.size(); ++k) {
            const CameraFrame* f = nullptr;
            for (auto& fr : in.frames)
                if (fr.camera_index == cams_[k]->index) f = &fr;
            if (!f) continue;
            Cam* cam = cams_[k].get();
            Image img{f->data, f->width, f->height, f->stride};
            std::vector<CameraHand>* out = &per_cam[k];
            bool detect = may_detect[k];
            jobs.push_back(std::async(std::launch::async, [this, cam, img, out, detect, &ignore = in.ignore_hands] {
                run_camera(*cam, img, detect, ignore, *out);
            }));
        }
        for (auto& j : jobs) j.get();
        std::vector<CameraHand> views;
        for (auto& v : per_cam) views.insert(views.end(), v.begin(), v.end());
        int64_t ts = in.frames.empty() ? 0 : in.frames[0].timestamp_ns;

        BackendOutput o;
        o.hands[0].side = Side::Left;
        o.hands[1].side = Side::Right;
        last_hands_.clear();
        bool seen[2] = {false, false};
        // Keep each hand's identity: the side it had last frame wins over this frame's left/right guess.
        FusePrevious prev;
        for (int k = 0; k < 2; ++k) {
            prev.valid[k] = ts - last_seen_ns_[k] < 300'000'000 && last_seen_ns_[k] != 0;
            prev.wrist[k] = last_wrist_[k];
        }
        for (Hand3D h : fuse(views, 0.12f, &prev)) {
            if (!plausible(h)) continue;
            int side = h.right ? 1 : 0;
            // No smoothing here: the drivers smooth in room space (head turns don't drag the hands).
            last_seen_ns_[side] = ts;
            last_wrist_[side] = h.joints[0];
            seen[side] = true;
            o.hands[side] = to_openxr(h, ts);
            last_hands_.push_back(h);
            if (!meta_direct_ && !stateless_) seed_other_cameras(h, in);
        }
        (void)seen;
        report(in);
        return o;
    }

    bool idle() const override {
        if (stateless_) return true;
        for (auto& c : cams_)
            if (c->tracks[0].active || c->tracks[1].active) return false;
        return true;
    }

private:
    // A hand found in 3D: start following it in cameras that see it but don't follow it yet (no detector needed).
    void seed_other_cameras(const Hand3D& h, const BackendInput& in) {
        for (auto& cp : cams_) {
            Cam& cam = *cp;
            int w = 0, ht = 0;
            for (auto& fr : in.frames)
                if (fr.camera_index == cam.index) w = fr.width, ht = fr.height;
            if (!w) continue;
            Track* slot = nullptr;
            HandLandmarks proj;
            int inside = 0;
            Pose cam_from_head = inverse(cam.head_from_camera);
            for (int j = 0; j < kMpJoints; ++j) {
                Vec3 p = transform(cam_from_head, h.joints[j]);
                double u = -1, v = -1;
                if (p.z > 0.05f && cam.kb4.project(p, u, v) && u > 8 && v > 8 && u < w - 8 && v < ht - 8) ++inside;
                proj.px[2 * j] = static_cast<float>(u);
                proj.px[2 * j + 1] = static_cast<float>(v);
            }
            if (inside < 17) continue;  // mostly out of this camera's view
            HandRect r = rect_from_landmarks(proj);
            bool known = false;
            for (Track& t : cam.tracks) {
                if (t.active && std::hypot(t.rect.cx - r.cx, t.rect.cy - r.cy) < 0.4f * std::max(t.rect.size, r.size)) known = true;
                if (!t.active && !slot) slot = &t;
            }
            if (known || !slot) continue;
            slot->active = true;  // checked by the landmark model next frame
            slot->seeded = true;
            slot->rect = r;
            ++cam.seeds;
        }
    }

    // Reject fused hands that can't be real: behind the face, out of reach, or the wrong size.
    // Check wrist-to-middle-knuckle (rigid palm bone) instead of wrist-to-fingertip minimum so tight fists stay valid.
    static bool plausible(const Hand3D& h) {
        Vec3 w = h.joints[0];
        float palm = distance(w, h.joints[9]);
        float span = distance(w, h.joints[12]);  // wrist to middle fingertip
        return w.z < 0.18f && length(w) < 1.1f && palm > 0.045f && palm < 0.16f && span < 0.30f;
    }

    // Meta's false-positive memory, per camera: a find in nearly the same place and size as one the landmark model
    // rejected is skipped while the head has moved less than 5 cm since, for false_find_s_ seconds.
    bool remembered_false(Cam& cam, const HandRect& r) {
        if (false_find_s_ <= 0 || !head_ok_) return false;
        auto now = Clock::now();
        auto& v = cam.false_finds;
        v.erase(std::remove_if(v.begin(), v.end(), [&](const Cam::FalseFind& f) {
                    return std::chrono::duration<double>(now - f.at).count() > false_find_s_ || distance(f.head, head_pos_) > 0.05f;
                }), v.end());
        for (const auto& f : v) {
            float ratio = r.size / std::max(f.r.size, 1.0f);
            if (std::hypot(f.r.cx - r.cx, f.r.cy - r.cy) < 0.25f * std::max(f.r.size, r.size) && ratio > 0.85f && ratio < 1.18f) {
                ++cam.false_skipped;
                return true;
            }
        }
        return false;
    }
    void remember_false(Cam& cam, const HandRect& r) {
        if (false_find_s_ <= 0 || !head_ok_) return;
        if (cam.false_finds.size() >= 4) cam.false_finds.erase(cam.false_finds.begin());
        cam.false_finds.push_back({r, head_pos_, Clock::now()});
    }

    void run_camera(Cam& cam, const Image& img, bool may_detect, const std::vector<Vec3>& ignore_hands,
                    std::vector<CameraHand>& out) {
        ++cam.frames;
        int active = 0;
        // Follow hands from last frame's landmarks (both crops at once when there are two).
        std::future<void> second;
        for (int i = 0; i < 2; ++i) {
            Track& t = cam.tracks[i];
            if (!t.active) continue;
            auto follow = [&cam, &img, &t, i] { t.lm = cam.models.landmarks(img, t.rect, i); };
            if (i == 0 && cam.tracks[1].active)
                second = std::async(std::launch::async, follow);
            else
                follow();
        }
        if (second.valid()) second.get();
        for (int i = 0; i < 2; ++i) {
            Track& t = cam.tracks[i];
            if (!t.active) continue;
            cam.landmark_ms += cam.models.slot_ms[i];
            ++cam.landmark_runs;
            t.active = t.lm.valid && t.lm.presence >= (t.seeded ? min_presence_ : keep_presence_);
            t.seeded = false;
            if (t.active) t.rect = rect_from_landmarks(t.lm);
        }
        // Two tracks on the same hand: keep the more confident one.
        Track& a = cam.tracks[0];
        Track& b = cam.tracks[1];
        if (a.active && b.active && std::hypot(a.rect.cx - b.rect.cx, a.rect.cy - b.rect.cy) < 0.4f * std::max(a.rect.size, b.rect.size))
            (a.lm.presence >= b.lm.presence ? b : a).active = false;
        for (const Track& t : cam.tracks) active += t.active;
        // Look for new hands: every frame when none is followed, else every few frames. The image is turned a
        // quarter more each time (hands at the slam cameras' odd angles are often only found turned).
        bool look = batch_now_ ? cam.batched
                               : may_detect && active < 2 && (active == 0 || cam.frames % detect_every_ == 0);
        std::vector<HandLandmarks> guesses;  // direct mode: Meta's finds, not followed here
        if (look) {
            std::vector<std::array<float, 2>> ignored_px;
            if (!ignore_hands.empty()) {
                Pose cam_from_head = inverse(cam.head_from_camera);
                for (const Vec3& hp : ignore_hands) {
                    Vec3 pc = transform(cam_from_head, hp);
                    double iu = 0, iv = 0;
                    if (pc.z > 0.05f && cam.kb4.project(pc, iu, iv) && iu >= -64 && iv >= -64 && iu <= img.width + 64 &&
                        iv <= img.height + 64)
                        ignored_px.push_back({static_cast<float>(iu), static_cast<float>(iv)});
                }
            }
            const int qt = cam.turn_order[cam.turn % 4];
            std::vector<HandRect> finds;
            if (!cam.meta.loaded() || !meta_only_) {
                for (const Palm& p : cam.models.detect_palms(img, qt, min_palm_)) finds.push_back(rect_from_palm(p));
                cam.detect_ms += cam.models.last_detect_ms;
            }
            if (cam.meta.loaded()) {
                // Meta's detector gives a center and size but no direction; the landmark model needs the hand
                // roughly upright in its crop, so try this camera's likely directions in turn, one per search.
                const auto& turns = cam.feed.turns_deg;
                float deg = turns.empty() ? 0 : turns[cam.turn % turns.size()];
                for (const auto& h : cam.batched ? cam.batch_finds : cam.meta.find(img, cam.feed, min_meta_)) {
                    if (meta_direct_) {
                        HandLandmarks g = guess_hand(h.cx, h.cy, h.size, deg, h.right);
                        g.presence = h.score;
                        guesses.push_back(g);
                    } else {
                        finds.push_back({h.cx, h.cy, h.size, deg * 0.01745329f});
                    }
                }
                if (!cam.batched) cam.detect_ms += cam.meta.last_ms;
            }
            cam.turn = (cam.turn + 1) % 4;
            ++cam.detect_runs;
            int checked = 0;
            constexpr int kMaxPalmChecks = 4;
            for (const HandRect& r : finds) {
                Track* slot = !cam.tracks[0].active ? &cam.tracks[0] : (!cam.tracks[1].active ? &cam.tracks[1] : nullptr);
                if (!slot || checked >= kMaxPalmChecks) break;
                bool known = false;  // already followed?
                for (const Track& t : cam.tracks)
                    if (t.active && std::hypot(t.rect.cx - r.cx, t.rect.cy - r.cy) < 0.5f * std::max(t.rect.size, r.size) * 0.5f)
                        known = true;
                for (const auto& ip : ignored_px)
                    if (std::hypot(r.cx - ip[0], r.cy - ip[1]) < 0.30f * r.size) known = true;
                if (known) continue;
                if (remembered_false(cam, r)) continue;
                ++checked;
                HandLandmarks lm = cam.models.landmarks(img, r);
                cam.landmark_ms += cam.models.last_landmark_ms;
                ++cam.landmark_runs;
                if (cam.meta.loaded() && lm.valid && lm.presence >= 0.2f && lm.presence < min_presence_) {
                    // Near miss on a guessed direction: crop again from what the landmark model saw, once.
                    lm = cam.models.landmarks(img, rect_from_landmarks(lm));
                    cam.landmark_ms += cam.models.last_landmark_ms;
                    ++cam.landmark_runs;
                }
                if (!lm.valid || lm.presence < min_presence_) {
                    remember_false(cam, r);
                    continue;
                }
                slot->active = true;
                slot->lm = lm;
                slot->rect = rect_from_landmarks(lm);
            }
        }
        // To 3D views.
        std::vector<const HandLandmarks*> seen;
        for (const Track& t : cam.tracks)
            if (t.active) seen.push_back(&t.lm);
        for (const HandLandmarks& g : guesses) seen.push_back(&g);
        for (const HandLandmarks* lmp : seen) {
            const HandLandmarks& lm = *lmp;
            CameraHand v;
            v.camera = cam.index;
            v.right = lm.is_right();
            v.right_score = lm.right_score;
            v.presence = lm.presence;
            v.origin = cam.head_from_camera.position;
            const Quat& R = cam.head_from_camera.orientation;
            for (int j = 0; j < kMpJoints; ++j) v.rays[j] = rotate(R, cam.kb4.unproject(lm.px[2 * j], lm.px[2 * j + 1]));
            // The metric shape is in image axes at the hand: build that local frame from the lens model.
            float cx = lm.px[18], cy = lm.px[19];  // middle-finger base
            Vec3 z = cam.kb4.unproject(cx, cy);
            Vec3 xr = cam.kb4.unproject(cx + 2.0f, cy);
            Vec3 x = normalize(xr - z * dot(xr, z), {1, 0, 0});
            Vec3 y = cross(z, x);
            for (int j = 0; j < kMpJoints; ++j) {
                Vec3 w = lm.world[j];
                v.shape[j] = rotate(R, x * w.x + y * w.y + z * w.z);
            }
            out.push_back(v);
        }
    }

    void report(const BackendInput& in) {
        auto now = Clock::now();
        if (std::chrono::duration<double>(now - last_log_).count() > 2.0) {
            std::string line;
            for (auto& c : cams_) {
                char b[200];
                auto st = [](const Track& t) -> std::string {
                    if (!t.active) return "-";
                    char s[16];
                    std::snprintf(s, sizeof(s), "%s%.2f", t.lm.is_right() ? "R" : "L", t.lm.presence);
                    return s;
                };
                std::string a = st(c->tracks[0]), bb = st(c->tracks[1]);
                std::snprintf(b, sizeof(b), " %s: %s %s (search %.1f ms x%d, landmarks %.1f ms x%d, handoffs %d%s)", c->name.c_str(),
                              a.c_str(), bb.c_str(), c->detect_runs ? c->detect_ms / c->detect_runs : 0.0, c->detect_runs,
                              c->landmark_runs ? c->landmark_ms / c->landmark_runs : 0.0, c->landmark_runs, c->seeds,
                              c->false_skipped ? (", " + std::to_string(c->false_skipped) + " known non-hands skipped").c_str() : "");
                c->false_skipped = 0;
                line += b;
                c->detect_ms = c->landmark_ms = 0;
                c->detect_runs = c->landmark_runs = c->seeds = 0;
            }
            std::string hands;
            for (auto& h : last_hands_) {
                char b[120];
                std::snprintf(b, sizeof(b), " %s hand %d cam(s) wrist (%+.2f %+.2f %+.2f)", h.right ? "right" : "left", h.cameras,
                              h.joints[0].x, h.joints[0].y, h.joints[0].z);
                hands += b;
            }
            std::printf("fht-trackerd: mediapipe:%s |%s\n", line.c_str(), hands.empty() ? " no hands" : hands.c_str());
            std::fflush(stdout);
            last_log_ = now;
        }
        if (!debug_dir_.empty() && std::chrono::duration<double>(now - last_debug_).count() > debug_every_s_) {
            write_debug(in);
            last_debug_ = now;
        }
    }

    // One PNG: every camera at half size (or 320 wide), landmarks drawn; plus the raw frames for offline work.
    void write_debug(const BackendInput& in) {
        std::time_t tt = std::time(nullptr);
        char stamp[32];
        std::strftime(stamp, sizeof(stamp), "%H%M%S", std::localtime(&tt));
        for (auto& c : cams_) {
            const CameraFrame* f = nullptr;
            for (auto& fr : in.frames)
                if (fr.camera_index == c->index) f = &fr;
            if (!f) continue;
            std::vector<uint8_t> img(static_cast<size_t>(f->width) * f->height);
            for (int y = 0; y < f->height; ++y)
                std::copy(f->data + static_cast<size_t>(y) * f->stride, f->data + static_cast<size_t>(y) * f->stride + f->width,
                          img.begin() + static_cast<size_t>(y) * f->width);
            std::string base = debug_dir_ + "/mp_" + stamp + "_" + c->name + "_" + std::to_string(f->width) + "x" +
                               std::to_string(f->height);
            if (FILE* fp = std::fopen((base + ".raw").c_str(), "wb")) {
                std::fwrite(img.data(), 1, img.size(), fp);
                std::fclose(fp);
            }
            for (const Track& t : c->tracks) {
                if (!t.active) continue;
                for (int j = 0; j < kMpJoints; ++j) {
                    int x = static_cast<int>(t.lm.px[2 * j]), y = static_cast<int>(t.lm.px[2 * j + 1]);
                    for (int dy = -3; dy <= 3; ++dy)
                        for (int dx = -3; dx <= 3; ++dx)
                            if (x + dx >= 0 && x + dx < f->width && y + dy >= 0 && y + dy < f->height)
                                img[static_cast<size_t>(y + dy) * f->width + x + dx] = 255;
                }
            }
            fht::png::write_png((base + ".png").c_str(), img.data(), f->width, f->height, 1);
        }
    }

    std::vector<std::unique_ptr<Cam>> cams_;
    std::vector<Hand3D> last_hands_;
    float min_palm_ = 0.25f, min_presence_ = 0.5f, keep_presence_ = 0.4f, min_meta_ = 0.6f;
    bool meta_only_ = false, meta_direct_ = false, stateless_ = false;
    int detect_every_ = 3;
    double idle_after_s_ = 5, idle_search_ms_ = 200;
    Clock::time_point last_hand_ = Clock::now(), last_idle_search_{};
    bool idle_logged_ = false;
    int detect_per_frame_ = 1;
    bool meta_batch_ = true, batch_now_ = false;
    double false_find_s_ = 0.0;
    bool head_ok_ = false;
    Vec3 head_pos_{};
    size_t next_detect_ = 0;
    int64_t last_seen_ns_[2] = {0, 0};
    Vec3 last_wrist_[2] = {};
    std::string debug_dir_;
    double debug_every_s_ = 3;
    Clock::time_point last_log_, last_debug_;
};

}  // namespace

std::unique_ptr<Backend> make_mediapipe_backend() { return std::make_unique<MediaPipeBackend>(); }

}  // namespace fht
