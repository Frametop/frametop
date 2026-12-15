// track/tracker.cpp with a palm detector (DetectorRounds): palms collected for a camera whose frame is missing
// from this step are not searched (they used to reach images.at() and throw), and the next camera's palms still
// reach the landmark backend. And a view whose camera stops sending frames waits for it at most
// Tracker::kWaitingNs, then is dropped. Fakes only: no models, no ft-npud.
//   build/trackerdet-test
#include "../track/landmarkbatch.h"
#include "../track/palmdetector.h"
#include "../track/tracker.h"

#include <cstdio>
#include <stdexcept>
#include <vector>

static int failures = 0;
#define CHECK(c)                                                         \
    do {                                                                 \
        if (!(c)) std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c), ++failures; \
    } while (0)

namespace {

// covers every camera; one palm per request, in the middle of the image
struct FakeDetector : PalmDetector {
    bool twins = false;
    bool left = false;
    std::vector<std::string> posted;
    std::string camera;
    bool covers(const std::string &) const override { return true; }
    bool post(const Image &, const std::string &cam) override {
        posted.push_back(cam), camera = cam, pending_ = true;
        return true;
    }
    bool collect(std::string &cam, std::vector<Palm> &out) override {
        pending_ = false;
        cam = camera;
        Palm p;
        p.center = {320, 240}, p.size = {80, 80}, p.score = 0.9;
        for (V2 &k : p.kp) k = {320, 240};
        p.kp[2] = {320, 200};
        out = {p};
        if (twins) {
            p.center[0] += 60;
            out.push_back(p);
        }
        if (left) {
            p.center[0] = 180;
            out.push_back(p);
        }
        return true;
    }
};

// records the images it was asked about; finds no hand there, or with `hand`, a hand in the middle of each crop
struct FakeBatch : LandmarkBatch {
    bool twins = false;
    std::vector<const uint8_t *> seen;   // each image's pixels
    bool hand = false;
    bool run(const std::vector<const Image *> &images, const std::vector<Roi> &rois, const std::vector<int> &,
             std::vector<Landmarks> &out) override {
        for (const Image *im : images) seen.push_back(im->data);
        out.assign(rois.size(), Landmarks{});
        if (hand)
            for (Landmarks &lm : out) {
                lm.presence = 1;
                lm.pts[0] = {320, 300};   // the wrist, then four joints a finger, upwards
                for (int k = 1; k < 21; ++k) lm.pts[k] = {280 + 20.0 * ((k - 1) / 4), 280 - 20.0 * ((k - 1) % 4 + 1)};
                for (int k = 0; k < 21; ++k)
                    lm.world[k][0] = (lm.pts[k][0] - 320) / 1000, lm.world[k][1] = (lm.pts[k][1] - 300) / 1000;
                if (twins) {
                    const double x = rois[&lm - out.data()].center[0];
                    lm.right = x < 250 ? 0.02 : 0.98;
                    for (auto &p : lm.pts) p[0] += x < 250 ? -140 : x > 350 ? 60 : 0;
                }
            }
        return true;
    }
};

bool traced(const std::vector<std::string> &trace, const std::string &what) {
    for (const std::string &line : trace)
        if (line.rfind(what, 0) == 0) return true;
    return false;
}

Camera cam(const std::string &name) {
    Camera c;
    c.name = name, c.width = 640, c.height = 480, c.fx = c.fy = 300, c.cx = 320, c.cy = 240;
    for (int i = 0; i < 3; ++i) c.R[i][i] = 1;
    return c;
}

}  // namespace

int main() {
    const std::map<std::string, Camera> cams = {{"a", cam("a")}, {"b", cam("b")}};
    Nets nets;   // unloaded: every camera is the detector's, so no CPU tile runs
    Pool pool(1, {0});
    Tracker tr(cams, nets, pool);
    FakeDetector det;
    FakeBatch batch;
    tr.set_palm_detector(&det);
    tr.set_landmark_batch(&batch);
    std::vector<uint8_t> pa(640 * 480, 0), pb(640 * 480, 0);
    const Image ia{pa.data(), 640, 480, 640}, ib{pb.data(), 640, 480, 640};
    const int64_t t0 = 10000000000, step_ns = 1000000000 / 15;   // t0: a search is due (none ran yet)
    try {
        tr.step({{"a", ia}, {"b", ib}}, t0);          // a search starts a round: a posted at the end
        CHECK(det.posted == std::vector<std::string>{"a"});
        tr.step({{"b", ib}}, t0 + step_ns);             // a's palms arrive, but a's frame is missing; b posted
        CHECK(batch.seen.empty());
        CHECK((det.posted == std::vector<std::string>{"a", "b"}));
        tr.step({{"a", ia}, {"b", ib}}, t0 + 2 * step_ns); // b's palms: searched in b's image
        CHECK(batch.seen.size() == 1 && batch.seen[0] == pb.data());
    } catch (const std::exception &e) {
        std::printf("FAIL: step threw %s\n", e.what());
        ++failures;
    }

    // a camera that stops joining sets: its hand's view waits a second, then goes
    {
        Tracker tr(cams, nets, pool);
        FakeDetector det;
        FakeBatch batch;
        batch.hand = true;
        std::vector<std::string> trace;
        tr.set_palm_detector(&det);
        tr.set_landmark_batch(&batch);
        tr.set_trace(&trace);
        try {
            tr.step({{"a", ia}, {"b", ib}}, t0);              // a posted
            tr.step({{"a", ia}, {"b", ib}}, t0 + step_ns);    // a's palm: a hand in a
            CHECK(!batch.seen.empty());
            int64_t t = t0 + step_ns;
            const int64_t last_a = t;
            while ((t += step_ns) - last_a <= Tracker::kWaitingNs) tr.step({{"b", ib}}, t);   // a stops
            CHECK(!traced(trace, "expired"));
            tr.step({{"b", ib}}, t);
            CHECK(traced(trace, "expired"));
        } catch (const std::exception &e) {
            std::printf("FAIL: step threw %s\n", e.what());
            ++failures;
        }
    }
    // Two crops far enough apart to track separately but on the same right wrist.
    // The gate sees both tracks, readers see one and the detector keeps searching.
    {
        const std::map<std::string, Camera> one = {{"a", cam("a")}};
        Tracker twins(one, nets, pool);
        FakeDetector palms;
        FakeBatch marks;
        marks.hand = marks.twins = palms.twins = true;
        twins.set_skeleton(false);
        twins.set_pair_sides(true);
        twins.set_near(0.15);
        twins.set_palm_detector(&palms);
        twins.set_landmark_batch(&marks);
        twins.step({{"a", ia}}, t0);
        for (int i = 1; i <= 6; ++i) {
            const auto tracked = twins.step({{"a", ia}}, t0 + i * step_ns);
            CHECK(tracked.size() == 2);
            for (const Hand *h : tracked) CHECK(h->right());
            CHECK(twins.published(tracked).size() == 1);
            if (tracked.size() == 2) CHECK(twins.published({tracked[1]}) == std::vector<const Hand *>{tracked[1]});
        }
        CHECK(palms.posted.size() >= 2);
        CHECK(twins.stats.twins == 6);
        // A view per track, room for two. The new left must stay after the search
        // frame even though both older tracks on the right have first pick by id.
        twins.set_hand_budget(2);
        palms.left = true;
        for (int i = 7; i <= 15; ++i) {
            const auto visible = twins.published(twins.step({{"a", ia}}, t0 + i * step_ns));
            if (i >= 10) CHECK(visible.size() == 2 && visible[0]->right() != visible[1]->right());
        }
    }
    std::printf(failures ? "trackerdet: %d failures\n" : "trackerdet: ok\n", failures);
    return failures != 0;
}
