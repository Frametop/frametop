// Multi-camera hand tracking (a port of frame-hands' Python prototype; the scheduling is
// described in hands/README.md). All 3D is metres in the head frame.
#pragma once

#include "calib.h"
#include "detrounds.h"
#include "landmarkbatch.h"
#include "nets.h"
#include "hidden.h"
#include "palmdetector.h"
#include "profile.h"
#include "skeleton.h"
#include "stacked.h"

#include <algorithm>
#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

// Runs batches of jobs on a few threads, each pinned to a core.
class Pool {
public:
    // One thread per entry of cpus, pinned there (round-robin if threads > cpus).
    Pool(int threads, const std::vector<int> &cpus);
    ~Pool();
    void run(std::vector<std::function<void()>> &jobs);

private:
    void loop(int cpu, int idx);
    std::vector<std::thread> threads_;
    std::mutex mu_;
    std::condition_variable wake_, done_;
    std::vector<std::function<void()>> *jobs_ = nullptr;
    size_t next_ = 0, finished_ = 0;
    bool stop_ = false;
};

struct Hand {
    int id = 0;
    V3 pts[21]{};               // as measured this frame; the tracker steers crops by these
    V3 smooth[21]{};            // filtered (One Euro, see Tracker::smooth): publish these
    bool quest_smoothed = false;   // this step's smooth and dpalm are Meta's model's filter's (track/questfilter.h)
    bool has_pts = false;
    double residual = -1;       // rms ray distance of the triangulation (m), the landmarks' median; -1: one view
    double res_pt[21]{};        // each landmark's (-1: one view)
    int nviews = 0;
    double right_score = 0.5;   // the model's right-hand score (these images aren't mirrored)
    double scale = 1.0;         // this user's hand size / the model's world landmarks
    int64_t seen_ns = 0;
    int frames = 0;
    double speed = 0;           // palm centre, m/s, smoothed
    int64_t last_ns = 0;
    V3 last_palm{};
    V3 dpalm{};                 // the filter's palm velocity, m/s
    int64_t smooth_ns = 0;
    double side_evidence = 0;   // log-odds of a right hand, from every reading, fading (Tracker::set_pair_sides)
    int side = -1;              // the side the pairing settled this step (0 left, 1 right), or -1: by right_score
    V3 eye{};                   // the centre of the cameras it was seen with this frame (depth is along eye -> point)
    V3 cams[skel::kMaxCams]{};  // each of those cameras' centres (ncams of them)
    int ncams = 0;
    skel::Fit fit;              // the skeleton fitted to pts (track/skeleton.h); fit.valid when it fitted this frame
    int quest_rejects = 0;      // consecutive Quest runs where !sure (reset when sure)
    int quest_absent = 0;       // consecutive Quest runs where !exists (reset when exists)
    bool quest_ever_led = false;// true once Quest has ever led this hand
    int64_t quest_retry_ns = 0; // last step this non-led hand ran fallback landmarks + Quest
    bool right() const { return side >= 0 ? side == 1 : right_score > 0.5; }
};

// A hand's measurement this frame, as the skeleton fit takes it (and ft-handreplay --fit-dump writes it).
inline skel::Obs observation(const Hand &h, int64_t t_ns) {
    skel::Obs o;
    std::copy(h.pts, h.pts + 21, o.pts);
    std::copy(h.res_pt, h.res_pt + 21, o.res_pt);
    o.right = h.right(), o.right_score = h.right_score, o.nviews = h.nviews, o.residual = h.residual;
    o.eye = h.eye, o.scale = h.scale, o.t_ns = t_ns, o.ncams = h.ncams;
    std::copy(h.cams, h.cams + skel::kMaxCams, o.cams);
    return o;
}

struct Stats {
    int palm_calls = 0, hand_calls = 0, sets = 0;
    double palm_ms = 0, hand_ms = 0, step_ms = 0;   // summed batch times
    int palm_batches = 0, hand_batches = 0;
    int npu_calls = 0, npu_fallbacks = 0;   // landmark calls the batch backend (the NPU) ran, and refused
    int det_rounds = 0, det_fallbacks = 0;  // cameras the palm detector searched, and searches it couldn't (tiles ran)
    double det_ms = 0;                      // steps' time posting and collecting its requests
    // why views and hands come and go
    int lost = 0;         // a tracked view's landmarks fell below min presence
    int handoff_miss = 0; // a view projected from the hand's 3D (new camera or retry) found no hand
    int dups = 0;         // the same hand twice in one camera
    int twins = 0;        // hand frames not published: another track on the same real hand was (track/twins.h)
    int stacked = 0;      // hands forgotten for sitting on another (track/stacked.h)
    int held_back = 0;    // hand frames not published: the Quest model leads and didn't have them (publish_hand)
    int splits = 0;       // a hand's views disagreed in 3D and were split
    int looked_behind = 0; // palm searches around a hand that hides another (track/hidden.h)
    int created = 0, merged = 0, forgotten = 0;   // merged: views re-paired across cameras
    // diagnostics: on stereo frames, each view's single-view palm distance / the stereo one
    std::vector<std::pair<int, double>> mono_ratio;   // (hand id, ratio)
    std::vector<double> mono_ratio_new;               // the same in a hand's first 10 frames: before it has
                                                      // learned its own size (what a profile's is for)
};

// A hand the landmark model found in one camera (Tracker::views_now, Tracker::exhaustive).
struct Seen {
    std::string cam;
    int hand = 0;           // the tracker's hand; 0 in exhaustive()
    Roi roi;
    Landmarks lm;
    V3 wrist{};             // exhaustive(): single-view 3D guess at the model's hand size
    int tile = -1;          // exhaustive(): the search tile whose palm gave this crop
};

class QuestHands;

class Tracker {
public:
    // max_views: the cameras a hand's landmarks run in a step at most
    Tracker(const std::map<std::string, Camera> &cams, const Nets &nets, Pool &pool, int max_views = 2);
    // images: calibration name -> frame. Returns the hands seen in this set.
    std::vector<const Hand *> step(const std::map<std::string, Image> &images, int64_t t_ns);
    // Seconds until the next frame set is worth processing (max_hz for fast hands, half that slow, 5 Hz none).
    double interval() const;
    // Slow hands get max_hz too, so every set with a hand in view is tracked (HANDS_FULL_RATE). No hand: still 5 Hz.
    void set_full_rate(bool on) { full_rate_ = on; }
    // The fastest rate interval() asks for (30 by default; XRService's 60 and 120 Hz SLAM modes allow more).
    void set_max_hz(double hz) { max_hz_ = std::clamp(hz, 10.0, 120.0); }
    double max_hz() const { return max_hz_; }
    // Research only (track/questhands.h): Meta's Quest hand model sets each hand's points after triangulation.
    // With lead (HANDS_ENGINE=quest), a hand it was sure of keeps being tracked by it alone (track/trackerquest.cpp):
    // its next crops come from its own points, the landmark model doesn't run on the hand, and its views follow
    // Meta's points, until the model is unsure and the landmark model takes the hand back.
    void set_quest(QuestHands *q, bool lead = false) { quest_ = q, quest_lead_ = q && lead; }
    // With lead: also publish the hands the model doesn't have, from Frametop's models (HANDS_QUEST_FALLBACK=1).
    // Off, published() keeps only the model's hands (questhands.h's publish_hand).
    void set_quest_fallback(bool on) { quest_fallback_ = on; }
    // Of HANDS (the last step()'s, or what the publish gate passed of them), the ones to publish. step() returns
    // every hand, held back or not, so the gate keeps judging a hand while the model has let go of it: a gate that
    // never saw it took it for new when the model took it again, and kept it out until two cameras saw it.
    std::vector<const Hand *> published(const std::vector<const Hand *> &hands);
    Stats stats;
    size_t views() const { return views_.size(); }
    std::vector<Seen> views_now() const;   // the views this step updated
    // Forget this camera's views, when it stops being tracked with (the upper cameras out of
    // step); views in cameras a set lacks otherwise wait for their next frame.
    void drop_camera(const std::string &name);
    // Every search tile in every camera, then landmarks on every palm: slow; for checking
    // what the scheduler misses (ft-handreplay --oracle).
    std::vector<Seen> exhaustive(const std::map<std::string, Image> &images);
    // Landmark presence a tracked view needs to stay (new views need min presence, 0.5). In
    // bright rooms the camera exposes for the room, the hands come out dim, and presence
    // dips under 0.5 for a frame at a time.
    void set_keep_presence(double p) { keep_presence_ = p; }
    // Misread guards, for fine-tuned landmark models (frame-hands' students): they stay sure of a
    // hand when two hands touch and can read the held hand as the other side, which made a split /
    // hand-over / duplicate loop. On: a reading of an established hand (5+ frames) whose side is
    // more than 0.7 off the hand's own is dropped (the hand-over crops it afresh next frame), and a
    // view split off where its hand already is in that camera is dropped instead of starting a new
    // hand. Off by default: the stock model's side is noisier and the first guard costs it tracking.
    void set_misread_guard(bool on) { misread_guard_ = on; }
    // Diagnostics (ft-handreplay --timeline): when set, every step appends one line per event that
    // makes views and hands come and go (lost, handoff miss, search, palm rejected, new, forgotten...),
    // so a gap in a hand's track can be put down to its cause. Off (null) live.
    void set_trace(std::vector<std::string> *trace) { trace_ = trace; }
    // Landmarks through a batch backend (the NPU student, track/npulandmarks.h) instead of Nets::landmarks on
    // the pool; a call it refuses runs on the pool as before. Null (the default): the pool only.
    void set_landmark_batch(LandmarkBatch *b) { batch_ = b; }
    // Palms from a detector over whole images (the NPU detector, track/npudetector.h) in the cameras it covers,
    // instead of the CPU palm search's tiles there (aimed and rotation tiles): a search starts a round, one
    // camera a step (DetectorRounds), and its palms are searched on the step after each. After a request fails,
    // the tiles as before until one succeeds. Null (the default): tiles only.
    void set_palm_detector(PalmDetector *d) { rounds_ = d ? std::make_unique<DetectorRounds>(*d) : nullptr; }
    // Re-acquiring lost hands: for window_s after a hand (seen 3+ frames) stops being seen, the palm
    // search puts up to `tiles` of its tiles on where that hand should be, in the cameras that see that
    // spot best, before its usual rotation; with every_step, it searches on every processed set while
    // such a hand is missing, not only 5 times a second. window_s 0: off (as before).
    void set_reacquire(double window_s, int tiles, bool every_step, double clear_m = 0.12) {
        reacquire_s_ = window_s, reacquire_tiles_ = tiles, reacquire_fast_ = every_step, reacquire_clear_ = clear_m;
    }
    // Two hands seen at once are one left and one right: when on, the pair's sides are settled together
    // each step from each hand's accumulated left/right evidence (plus, weakly, which is further left),
    // instead of each hand by its own running average, which let both hands be called the same side.
    void set_pair_sides(bool on) { pair_sides_ = on; }
    // A palm the search finds is skipped as a hand already tracked when its crop's centre is within
    // this share of the crop's size of a tracked view's crop in that camera (0.5 before 2026-10-08).
    // Smaller lets a hand right beside a tracked one be found; its landmarks then decide (same_hand).
    void set_near(double frac) { near_frac_ = frac; }
    // How long a lost hand tracked for 30+ frames is kept (not published) while its crops are retried
    // where it was heading, before it's forgotten. Newer hands get 0.3 s (as all did before 2026-10-08).
    void set_hold(double s) { hold_s_ = std::max(0.3, s); }
    // Palm search tiles per round with no hand tracked, and with one (3 and 2 before 2026-10-08). A
    // round runs its tiles in parallel, one per model thread, so up to --threads tiles cost one
    // tile's wall time (but each tile's CPU).
    void set_search_budget(int none, int one) { search_budget_ = std::max(1, none), search_budget1_ = std::max(1, one); }
    // Landmark crops a step at most (4): the hands' best views past it wait for a later step. With 2 an NPU
    // request stays a 2-crop DSP job.
    void set_hand_budget(int n) { hand_budget_ = std::max(1, n); }
    // Testing re-acquisition (ft-handreplay --drop-every): until until_ns, the landmark model "misses"
    // this hand: its views read presence 0, and new views within 15 cm of where it was are dropped.
    // Returns false if there's no such hand with 3D.
    // With keep, every hand but that one is missed, wherever it is (as when that one hides the other).
    bool blind(int id, int64_t until_ns, int keep = 0);
    // Testing stacked hands (ft-handreplay --stack-every): puts hand ID's points and side on hand ONTO's, as when its
    // crop slides onto the other hand. False unless Meta's model leads both.
    bool stack(int id, int onto);
    void set_unstack(bool on) { unstack_ = on; }   // dropping them (track/stacked.h); on
    void set_look_behind(bool on) { look_behind_ = on; }   // searching around a hand that hides another (track/hidden.h); on
    // The palm search's tiles, a line each: index, camera, centre, size, rotation, weight.
    std::vector<std::string> describe_tiles() const;
    // The skeleton fit (track/skeleton.h), after each hand's 3D. On by default.
    void set_skeleton(bool on) { skeleton_on_ = on; }
    skel::Skeleton &skeleton() { return skel_; }
    // The wearer's hand size (track/profile.h), per side (0 left, 1 right): learned from every clean
    // stereo frame, like Hand::scale, but kept past the hand, and by a profile past the run. When on,
    // a new hand starts at this run's settled scale (falling back to the saved prior before this run
    // settles) instead of at the model's average hand (1.0), so the first one-view frames of a hand
    // this wearer's size aren't placed nearer or further than it is. Off by default, so old replays
    // repeat; ft-hands turns it on with the profile.
    void set_user_scale(bool on) { user_scale_on_ = on; }
    void set_scale_prior(int side, const profile::Running &r) { prior_scale_[side > 0] = r; }
    void clear_scale_prior() { prior_scale_[0] = prior_scale_[1] = {}; }
    const profile::Running &user_scale(int side) const { return user_scale_[side > 0]; }
    double start_scale() const;   // a new hand's: the settled sides' mean (its side isn't known yet), else 1
    // Where the palm search finds this wearer's hands (profile::TileStat). When on, the rotation
    // counts each tile it tries with no tracked hand in it, and each hand that turns up there, and
    // gives a tile credit by its fixed weight times profile::tile_boost: the tiles the wearer's hands
    // come into view in come round up to 4 times as often, the others at least half as often. Off by
    // default, so old replays repeat. Counts are per camera, in the tiles' order.
    void set_tile_learning(bool on) { tile_learning_ = on; }
    std::map<std::string, std::vector<profile::TileStat>> tile_stats() const;
    void seed_tile_stats(const std::map<std::string, std::vector<profile::TileStat>> &stats);
    // One view's 3D hand: each landmark along its ray, as far as how big the palm looks says
    // for a hand `scale` times the model's (Hand::scale). False if the palm is degenerate.
    static bool single_view(const Camera &cam, const Landmarks &lm, double scale, V3 out[21]);
    // LM's world landmarks from 3D points PTS (Meta's, for a hand the Quest model leads): about their centre, at a
    // hand `scale` times the model's. The pinch, grip and curl tests read only distances between them.
    static void world_from_points(const V3 pts[21], double scale, Landmarks &lm);
    // Cameras a and b's images were under each other's names (the side cameras, track/sides.h):
    // each view moves to the other camera (its crop is in the image's pixels, so it keeps
    // following its hand), and every hand's 3D starts over from its views at the next step.
    void exchange(const std::string &a, const std::string &b);

    // How long a view waits for its camera's next frame before it's dropped: a camera that stops joining sets (the
    // upper ones out of step, a colour module unplugged) would otherwise hold its hands' ids as tracked for good,
    // and the palm search, which skips tracked hands, would never look for them again.
    static constexpr int64_t kWaitingNs = 1'000'000'000;
private:
    struct View {
        const Camera *cam;
        Roi roi;
        int hand = 0;           // 0: not assigned yet
        Landmarks lm;
        bool has_lm = false;
        int frames = 0;
        bool fresh = false;     // lm is from this step
        int64_t seen_ns = 0;    // the step its lm last came from (a waiting view expires: kWaitingNs)
    };
    struct Tile {
        static constexpr int kBlocks = 4;    // 4x4 grid of 2x2-averaged blocks (~0.04 us to sample)
        const Camera *cam;
        V2 center;
        double size, rotation, weight, credit = 0;
        uint8_t blk[kBlocks * kBlocks]{};    // last scanned block means (for motion gating)
        int blk_mean = 0;
        int64_t blk_ns = 0;
        bool has_blk = false;
    };
    void run_landmarks(const std::map<std::string, Image> &images, std::vector<View *> &views);
    // set_quest's lead: the held hands through Meta's model; LED gets those it was sure of (their pts and views set
    // from its points), RAN every hand it ran on
    void lead_with_quest(const std::map<std::string, Image> &images, int64_t t_ns, std::vector<View> &live,
                         std::set<int> &led, std::set<int> &ran);
    bool follow_quest(Hand &hand, const V3 pts[21], const std::map<std::string, Image> &images, std::vector<View> &live);
    // a led hand's points and palm velocity from the model's own filter (QuestHands::Hand::smooth), this step
    static void take_quest_smooth(Hand &hand, const V3 smooth[21], V3 palm_vel);
    // forgets the led hands on another's real hand (track/stacked.h), with their views in LIVE and WAITING
    void drop_stacked(int64_t t_ns, std::set<int> &led, std::vector<View> &live, std::vector<View> &waiting);
    bool hand_3d(Hand &hand, std::vector<View *> views, int64_t t_ns);
    double pair_cost(const View &a, const View &b) const;
    double size_misfit(const std::vector<const View *> &views, const V3 *pts) const;
    void associate();
    static void smooth(Hand &h, int64_t t_ns);
    bool inside(const Camera &cam, V2 uv) const;
    void add_tiles(const Camera &cam, double frac, int gx, int gy);
    double tile_rotation(const Camera &cam, V3 p) const;
    // a hand that stopped being seen: where and how fast it was
    struct Lost {
        int id;
        V3 palm, vel;
        int64_t t_ns;
    };
    std::vector<Lost> lost_;
    bool pair_sides_ = false;
    int blind_id_ = 0, blind_keep_ = 0;
    int64_t blind_until_ = 0;
    V3 blind_at_{};
    double near_frac_ = 0.5;
    double hold_s_ = 0.3;
    double max_hz_ = 30;
    bool full_rate_ = false;
    double reacquire_s_ = 0, reacquire_clear_ = 0.12;   // a lost hand this near a tracked one isn't aimed at
    int reacquire_tiles_ = 2;
    bool reacquire_fast_ = false;

    std::map<std::string, const Camera *> cams_;
    const Nets &nets_;
    LandmarkBatch *batch_ = nullptr;
    std::unique_ptr<DetectorRounds> rounds_;
    Pool &pool_;
    int max_views_, hand_budget_ = 4, search_budget_ = 3, search_budget1_ = 2;
    double min_presence_ = 0.5, keep_presence_ = 0.5;
    bool misread_guard_ = false;
    std::vector<std::string> *trace_ = nullptr;
    void note(const char *fmt, ...) const __attribute__((format(printf, 2, 3)));
    bool skeleton_on_ = true;
    QuestHands *quest_ = nullptr;
    bool quest_lead_ = false, quest_fallback_ = false;
    std::set<int> quest_led_;   // the last step()'s hands with Meta's points
    StackedHands stacked_;
    HiddenHand hidden_;
    bool unstack_ = true, look_behind_ = true;
    skel::Skeleton skel_;
    bool user_scale_on_ = false;
    profile::Running prior_scale_[2];  // left, right (loaded prior; read-only during a run)
    profile::Running user_scale_[2];   // left, right (this run's fresh samples)
    bool tile_learning_ = false;
    std::vector<profile::TileStat> tile_stats_;   // one per tile, as tiles_
    std::vector<View> views_;
    std::map<int, Hand> hands_;
    std::vector<Tile> tiles_;
    int next_id_ = 1;
    int64_t last_ns_ = 0, search_ns_ = 0, reacquire_ns_ = 0, quiet_search_ns_ = 0;
};
