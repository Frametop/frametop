// How a hand Meta's Quest model leads is smoothed before it's published (HANDS_ENGINE=quest; track/questhands.h).
//
// The landmark model's hands are smoothed point by point with one cutoff for the whole hand, opened by the palm's
// speed (Tracker::smooth, track/handsmooth.h), so the hand's shape stays together. On Meta's hands that made a
// finger that moves while the palm rests trail it by about 80 ms (a 2 Hz cutoff), and a palm that turns while its
// centre stays put trail too. This filter works in the model's own terms instead: its wrist position, its wrist
// rotation, and its 20 joint angles, four a digit. Each is a One Euro filter (Casiez et al., 2012) opened by its
// own speed: the wrist's by how fast it moves, its rotation by how fast it turns, and each digit's four angles by
// the fastest of them, so a tapping finger is followed at once while the rest of a resting hand stays still. The
// hand is then posed from the filtered angles, so its bones keep their lengths.
//
// The model's own uncertainty (its sigmas, one a landmark) scales each digit's cutoffs and the wrist's: a digit it
// is less sure of than sigma_ref is smoothed harder, one it is surer of more lightly, within sigma_k.
//
// ft-questtune (track/questtune.cpp) scores these settings on recordings.
#pragma once

#include "questgeom.h"

struct QuestFilterParams {
    double pos_min = 0.3, pos_beta = 60;   // the wrist's position: Hz still, and Hz more per m/s
    double rot_min = 0.3, rot_beta = 9;    // its rotation: Hz still, and Hz more per rad/s
    double ang_min = 0.5, ang_beta = 4;    // a digit's angles: Hz still, and Hz more per rad/s of its fastest
    double d_cutoff = 10;                  // Hz: the speeds that open the cutoffs
    double sigma_ref = 0;                  // the uncertainty (the model's sigma units) the cutoffs are set for; 0: off
    double sigma_k[2] = {0.5, 2.0};        // how far the sigmas scale a cutoff, down and up
    double gap_s = 0.3;                    // longer between steps: start over
};

class QuestFilter {
public:
    struct Pose {
        quest::Angles angles{};
        quest::Mat4 wrist;   // as the model gives it: a right hand's includes the mirror
    };
    explicit QuestFilter(const QuestFilterParams &p = {}) : p_(p) {}
    void reset() { have_ = false; }
    // The filtered pose for the model's RAW at T_S seconds. SIGMA: its 21 landmarks' uncertainty, in its landmark
    // order (questgeom.h), or null.
    const Pose &step(double t_s, const Pose &raw, const float *sigma);
    // the wrist's filtered velocity (m/s) and angular velocity (rad/s), in the frame the poses are in
    V3 velocity() const { return vel_; }
    V3 angular_velocity() const { return angvel_; }
    // the velocity of point P (moving with the wrist, P in the poses' frame)
    V3 velocity_at(V3 p) const;

private:
    QuestFilterParams p_;
    bool have_ = false;
    double t_ = 0;
    Pose out_;
    double rot_[4] = {1, 0, 0, 0};   // the filtered wrist rotation (w x y z), mirror taken out
    V3 vel_{}, angvel_{};
    double rate_[20]{};              // each joint angle's filtered rate, rad/s
};
