// Tracker's lead mode for Meta's Quest hand model (Tracker::set_quest with lead, HANDS_ENGINE=quest): a hand the
// model was sure of at its last run is tracked by it alone. Its crops come from its own points of the step before
// (moved on by the hand's palm velocity), so neither the landmark model nor the triangulation runs on it, and its
// views are set from its points, so the rest of the tracker (the palm search's "already tracked" test, the
// hand-over when the model lets go) sees the hand where the model has it.
#include "questhands.h"
#include "tracker.h"

#include <algorithm>

namespace {

constexpr double kAheadMaxS = 0.05;   // how far ahead of its last points a hand's crops look at most
constexpr int kMinFront = 21;         // a camera follows the hand only if every point is in front of it

}  // namespace

void Tracker::lead_with_quest(const std::map<std::string, Image> &images, int64_t t_ns, std::vector<View> &live,
                              std::set<int> &led, std::set<int> &ran) {
    std::vector<QuestHands::Hand> batch;
    for (auto &[id, h] : hands_) {
        if (blind_until_ > t_ns && (id == blind_id_ || (hands_.count(blind_keep_) && id != blind_keep_))) continue;
        if (!h.has_pts || !quest_->holds(id, t_ns)) continue;
        QuestHands::Hand q;
        q.id = id, q.right = h.right(), q.palm_vel = h.dpalm;   // kept when the model's filter starts afresh
        const V3 ahead = h.dpalm * std::clamp((t_ns - h.seen_ns) / 1e9, 0.0, kAheadMaxS);
        for (int k = 0; k < 21; ++k) q.pts[k] = h.pts[k] + ahead;
        batch.push_back(q);
    }
    if (batch.empty()) return;
    quest_->run(batch, images, cams_, t_ns);
    for (const QuestHands::Hand &q : batch) {
        ran.insert(q.id);
        Hand &h = hands_[q.id];
        if (q.sure && follow_quest(h, q.pts, images, live)) {
            led.insert(q.id);
            h.quest_rejects = 0;
            h.quest_absent = 0;
            h.quest_ever_led = true;
            if (q.smoothed) take_quest_smooth(h, q.smooth, q.palm_vel);
            note("quest-lead %d", q.id);
        } else {
            ++h.quest_rejects;
            h.quest_absent = q.exists ? 0 : h.quest_absent + 1;
            note("quest-unsure %d", q.id);
        }
    }
}

void Tracker::drop_stacked(int64_t t_ns, std::set<int> &led, std::vector<View> &live, std::vector<View> &waiting) {
    std::vector<StackedHands::Hand> hands;
    for (int id : led) hands.push_back({id, hands_[id].pts, hands_[id].frames, quest_->doubt(id)});
    for (size_t i = 0; trace_ && i < hands.size(); ++i)
        for (size_t j = i + 1; j < hands.size(); ++j) {
            const double mm = 1000 * StackedHands::apart(hands[i].pts, hands[j].pts);
            if (mm < 80) note("led-apart %d %d %.1f mm doubt %.4f %.4f", hands[i].id, hands[j].id, mm, hands[i].doubt, hands[j].doubt);
        }
    if (!unstack_) return;
    for (int id : stacked_.step(hands, t_ns)) {
        note("stacked %d", id);
        ++stats.stacked;
        led.erase(id);
        std::vector<HiddenHand::Seen> others;
        for (int o : led) others.push_back({o, hands_[o].pts[9]});
        hidden_.lost(hands_[id].pts[9], others, t_ns);   // it was there as its own hand went out of sight
        hands_.erase(id);
        for (auto *views : {&live, &waiting})
            views->erase(std::remove_if(views->begin(), views->end(), [&](const View &v) { return v.hand == id; }),
                         views->end());
    }
}

// The model's own filter's points and palm velocity (track/questfilter.h) in place of Tracker::smooth's, this step.
void Tracker::take_quest_smooth(Hand &hand, const V3 smooth[21], V3 palm_vel) {
    std::copy(smooth, smooth + 21, hand.smooth);
    hand.dpalm = palm_vel;
    hand.quest_smoothed = true;
}

void Tracker::world_from_points(const V3 pts[21], double scale, Landmarks &lm) {
    V3 centre{0, 0, 0};
    for (int k = 0; k < 21; ++k) centre = centre + pts[k] * (1.0 / 21);
    const double unscale = scale > 0 ? 1 / scale : 1;
    for (int k = 0; k < 21; ++k)
        for (int c = 0; c < 3; ++c) lm.world[k][c] = (pts[k][c] - centre[c]) * unscale;
}

// HAND's points and its views in this set's cameras (the max_views_ that see it most squarely) from Meta's PTS:
// each view's landmarks are the points projected, at presence 1, and its world landmarks Meta's points. False when
// no camera here sees it.
bool Tracker::follow_quest(Hand &hand, const V3 pts[21], const std::map<std::string, Image> &images,
                           std::vector<View> &live) {
    struct Option {
        double off;
        const Camera *cam;
        Landmarks lm;
    };
    std::vector<Option> options;
    for (auto &[name, cam] : cams_) {
        if (!images.count(name)) continue;
        Option o{0, cam, {}};
        int front = 0;
        for (int k = 0; k < 21; ++k) {
            double z;
            o.lm.pts[k] = cam->project(pts[k], &z);
            front += z > 0;
        }
        const V2 centre = (o.lm.pts[0] + o.lm.pts[5] + o.lm.pts[9] + o.lm.pts[13] + o.lm.pts[17]) * 0.2;
        if (front < kMinFront || !inside(*cam, centre)) continue;
        o.off = cam->off_axis(centre);
        o.lm.presence = 1, o.lm.right = hand.right_score;
        options.push_back(o);
    }
    if (options.empty()) return false;
    for (Option &o : options) world_from_points(pts, hand.scale, o.lm);
    std::sort(options.begin(), options.end(), [](const Option &a, const Option &b) { return a.off < b.off; });
    if (int(options.size()) > max_views_) options.resize(size_t(max_views_));

    std::copy(pts, pts + 21, hand.pts);
    hand.has_pts = true;
    hand.nviews = int(options.size());
    hand.residual = 0;
    std::fill(hand.res_pt, hand.res_pt + 21, 0.0);
    hand.ncams = 0;
    hand.eye = {0, 0, 0};
    for (const Option &o : options) {
        View *v = nullptr;
        for (View &l : live)
            if (l.hand == hand.id && l.cam == o.cam) v = &l;
        if (!v) {
            live.push_back(View{o.cam, {}, hand.id, {}, false, 0});
            v = &live.back();
        }
        v->lm = o.lm, v->has_lm = true, v->fresh = true, v->roi = roi_from_points(o.lm.pts);
        ++v->frames;
        if (hand.ncams < skel::kMaxCams) hand.cams[hand.ncams++] = o.cam->origin;
        hand.eye = hand.eye + o.cam->origin;
    }
    hand.eye = hand.eye * (1.0 / double(options.size()));
    // its views in cameras it doesn't follow now end with this step (Tracker::step keeps only the fresh ones); the
    // hand-over crops it there again if the landmark model takes it back
    return true;
}
