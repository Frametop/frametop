// Research only: Meta's Quest hand pose model (DPE, from the wearer's own Quest's firmware, rebuilt as ONNX files
// by UmeFrame's model tools) sets a tracked hand's 21 points, in place of the landmark model's triangulated ones.
// Nothing of Meta's is in this repo: HANDS_QUEST names a private folder with fwdpe_1view, fwdpe_2view and
// fwdpe_scale (.onnx, or _int8.onnx) and hand_model.json, and, from hands/quest/convert.py, the backbone split off
// (quest_backbone.npz, which ft-npud serves, and quest_backbone.id) and the heads without it (fwdpe_*_head.onnx).
//
// Each step, for every hand: the two cameras that see the hand's points best each get a 96x96 crop around them
// (head up, mirrored for a right hand). The views' image backbone runs on the NPU, all hands' views in one
// ft-npud request, when ft-npud serves this conversion's backbone (track/questfeatures.h), and the model's heads
// on the CPU; otherwise the whole model runs on the CPU, through ONNX Runtime. The model returns joint angles and
// a wrist pose, carrying its memory to the next step. The points it gives replace the hand's when its
// hand-existence score and its own uncertainty say it is sure. A sizing model sets the wearer's hand size from
// two-view frames.
#pragma once

#include "calib.h"
#include "geom.h"
#include "nets.h"
#include "ortrun.h"
#include "questfilter.h"
#include "questgeom.h"

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

class QuestFeatures;

struct QuestSettings {
    std::string dir;       // the model folder
    std::string ort_lib;   // libonnxruntime.so
    bool int8 = true;
    int threads = 2;
    double existence_min = 0.5;   // Meta's gate
    double doubt_sigma = 0.017;   // UmeFrame's: mean landmark uncertainty above this is unsure
    int grace = 2;                // doubtful runs in a row a led hand keeps the model's points through (keep_points)
    double focal = 0.95;          // crop zoom (UmeFrame's, for a hand at rest)
    bool filter = true;           // smooth a used run's points with QuestFilter (HANDS_QUEST_FILTER=0: off)
    QuestFilterParams filter_params;
    // Each hand one view a step, its two best cameras in turn, with the one-view head (HANDS_QUEST_ONE_VIEW=1): half
    // the backbone's work. Both views while the sizing model has its first samples, and every 8th step after.
    bool one_view = false;
};

// Whether a run's points are used. SURE: they passed both gates. EXISTS: the hand-existence gate passed (only the
// uncertainty didn't). HELD: the model led the hand at its last run. DOUBTED: the doubtful runs in a row kept so
// far, updated. A led hand keeps the model's points through GRACE doubtful runs in a row: handing it back to the
// landmark model costs a landmark step (about 6 ms on the CPU while ft-npud serves the backbone) and often only
// for the model to take it again a step later. A hand the model says is gone is handed back at once.
bool keep_points(bool sure, bool exists, bool held, int grace, int &doubted);

// Whether the tracker publishes a hand this step. LEAD: HANDS_ENGINE=quest (Tracker::set_quest's lead); LED: the
// model has the hand's points this step; FALLBACK: HANDS_QUEST_FALLBACK=1. While the model leads, a hand it doesn't
// have is still tracked by Frametop's models, which find hands for it and hand them over, but goes no further:
// Frametop's landmark model on a hand the model let go of merged or dropped hands held together, where a missing
// hand is less harm than a wrong one (a held grab outlasts it, HANDS_HOLD_LOST_MS). FALLBACK publishes it as before.
bool publish_hand(bool lead, bool led, bool fallback);

class QuestHands {
public:
    // The ONNX Runtime the release's image already has (Frametop's voice, through sherpa-onnx), or "".
    static std::string image_runtime();
    // A source install's (no image venv): Frametop Voice's build/venv in the tree EXE (ft-hands,
    // TREE/hands/build/ft-hands) was built in, or "" when Voice isn't built there.
    static std::string source_runtime(const std::string &exe = "/proc/self/exe");
    bool load(const QuestSettings &s, std::string &err);
    // The backbone on the NPU (null: the whole model on the CPU). Used only when the folder has the heads and the
    // backbone's id (has_heads).
    void set_features(QuestFeatures *f) { features_ = f; }
    bool has_heads() const { return heads_; }
    // QuestSettings::filter and its settings
    void set_filter(bool on, const QuestFilterParams &p = {}) { s_.filter = on, s_.filter_params = p; }
    void set_one_view(bool on) { s_.one_view = on; }
    uint64_t backbone_id() const { return backbone_id_; }

    struct Hand {
        int id = 0;
        bool right = false;
        V3 pts[21]{};       // in: where the hand is (head frame, MediaPipe order); out: Meta's points when sure
        bool sure = false;  // out
        // out, when sure and QuestSettings::filter: the points smoothed (track/questfilter.h), and their palm's
        // velocity (m/s)
        bool smoothed = false;
        V3 smooth[21]{};
        V3 palm_vel{};
    };
    // A run whose points were used, as the model gave them (for ft-handreplay --quest-runs and ft-questtune)
    struct Run {
        int id = 0;
        bool right = false;
        int64_t t_ns = 0;
        quest::Angles angles{};
        quest::Mat4 wrist;
        float sigma[21]{};
        double scale = 1;
    };
    std::function<void(const Run &)> on_run;
    // A hand the model said is there, for the desk keyboard (track/deskpub.h): its points as the model gave them
    // (head frame, UmeTrack's order), and the image features it saw them with.
    struct Seen {
        int id = 0;
        bool right = false;
        float confidence = 0;   // the hand-existence score; 0 when the points didn't pass doubt_sigma
        quest::Points pts{};
        std::vector<float> features;   // 128, or none from a model without them
    };
    // The hands of the step at T_NS (run() goes twice in a step that takes over a hand): none if it had no run.
    const std::vector<Seen> &seen_at(int64_t t_ns) const {
        static const std::vector<Seen> none;
        return t_ns == seen_ns_ ? seen_ : none;
    }
    // One step for every hand (see the top). False for the hands it isn't sure of: their pts stay as they were.
    void run(std::vector<Hand> &hands, const std::map<std::string, Image> &images,
             const std::map<std::string, const Camera *> &cams, int64_t t_ns);
    // The model was sure of hand ID at its last run, and that run is recent enough to carry its memory to T_NS:
    // it holds the hand, so the hand's next crops can come from its own points.
    bool holds(int id, int64_t t_ns) const;
    // Its uncertainty about hand ID at that run: its landmarks' mean (m).
    double doubt(int id) const;

    struct Stats {
        int calls = 0, used = 0, unsure = 0, no_crop = 0, errors = 0, two_view = 0;
        int kept = 0;                       // unsure, but used (keep_points' grace)
        int npu_views = 0, cpu_views = 0;   // views whose backbone ran on the NPU, and on the CPU
        double ms = 0;                      // run()'s time, summed
        double apart_mm = 0;   // summed over used frames: the mean distance from the points it replaced
    };
    Stats stats;
    double hand_scale() const { return scale_; }
    int size_samples() const { return int(sizes_.size()); }

private:
    struct State {
        std::vector<float> mem;
        quest::Mat4 prev_cam0;
        bool has_mem = false, right = false, sure = false;
        double doubt = 0;  // the last run's mean landmark uncertainty
        int doubted = 0;   // keep_points' count
        unsigned turn = 0;  // QuestSettings::one_view's steps
        QuestFilter filter;
        int64_t t_ns = 0;
    };
    // A hand's step: its crops and the model's inputs but the views (images, or the backbone's features)
    struct Job {
        Hand *hand = nullptr;
        State *st = nullptr;
        std::vector<quest::CropCamera> crops;
        std::vector<const Camera *> cams;
        std::vector<quest::Mat4> E;
        Tensor views, xf_view, xf_canon, mem_in, xf_mem;
        bool features = false;   // views holds the backbone's features (the heads run), else images (the whole model)
        bool held = false;       // the model led the hand at its last run
        // the model's outputs (infer)
        Tensor ja{"joint_angles", {}, {}}, wp{"wrist_pts", {}, {}}, sg{"sigmas", {}, {}}, mo{"mem_out", {}, {}},
            he{"hand_existence", {}, {}}, mv{"mv_img_features", {}, {}};
        bool ran = false;
        std::string err;
        int V() const { return int(crops.size()); }
    };
    bool prepare(Hand &hand, const std::map<std::string, Image> &images,
                 const std::map<std::string, const Camera *> &cams, int64_t t_ns, Job &job);
    void backbone_on_npu(std::vector<Job> &jobs, const std::map<std::string, Image> &images);
    // Every job's heads (or whole model), the hands at once, each on a thread of its own: they only read the
    // skeleton and the models, which ONNX Runtime runs concurrently.
    void infer(std::vector<Job> &jobs);
    void infer(Job &job, const Tensor &axes, const Tensor &rest);
    void finish(Job &job, int64_t t_ns);
    void measure_size(const Job &job);
    void log_stats(int64_t t_ns);

    QuestSettings s_;
    OrtModel net_[2], scale_net_;     // the whole model (images in)
    OrtModel head_[2], scale_head_;   // the heads (the backbone's features in), with heads_
    bool heads_ = false;
    uint64_t backbone_id_ = 0;
    QuestFeatures *features_ = nullptr;
    bool existence_ = false;
    bool img_features_ = false;   // the model gives the image features (UmeTrack's doesn't)
    std::vector<Seen> seen_;
    int64_t seen_ns_ = 0;
    size_t mem_size_ = 0;
    std::vector<int64_t> mem_shape_;
    quest::Skeleton generic_, skel_;
    double scale_ = 1.0;
    std::vector<double> sizes_;
    int size_calls_ = 0;
    std::map<int, State> state_;
    std::string last_err_;
    int64_t log_ns_ = 0;
    Stats logged_;   // stats at the last log line
};

// ft-hands' and ft-handreplay's setup: the model folder DIR, ONNX Runtime at ORT ("": the image's), int8 or float
// files, THREADS. Null, with the reason on stderr, when it can't be loaded: hands are then tracked without it.
std::unique_ptr<QuestHands> make_quest_hands(const std::string &dir, const std::string &ort, bool int8, int threads);
