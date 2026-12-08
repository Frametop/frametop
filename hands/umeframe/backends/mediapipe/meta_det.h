// Meta's hand detector DET_V81 (Lumince's ONNX export; built on the user's PC: Meta's weights),
// used to find new hands for the MediaPipe landmark model to confirm and place.
//
// The network takes 4 camera images [1,4,128,160] and mixes them inside, trained on Quest cameras. With the Frame's
// cameras all together it finds only ~58% of hands, but fed one camera at a time (the other inputs black) it finds
// ~70% vs MediaPipe palm search's ~42% (dev/det_order_search.py on a Frame recording). Each camera has a best input
// slot and orientation, set per camera name below (from that search). Outputs per slot and hand (0 left, 1 right):
// position (0-1 of the slot's image), a size (~hand width / image width), and a presence score (Meta cuts at 0.6).
#pragma once
#include <string>
#include <vector>

#include "backends/mediapipe/mp_hands.h"
#include "backends/ort_session.h"

namespace fht::mediapipe {

// A hand for the tracker to start from, made from one of Meta's boxes alone (no landmark model): an average hand
// (measured on our recording) placed on the box, turned to `deg` (0 = fingers up), right or left. Meta's tracking
// model then works out the real pose, and its hand-existence score throws out wrong guesses.
HandLandmarks guess_hand(float cx, float cy, float box_size, float deg, bool right);

class MetaDetector {
public:
    struct Found {
        float score = 0;
        float cx = 0, cy = 0;  // image pixels
        float size = 0;        // suggested landmark crop side, image pixels
        bool right = false;    // the detector's own hand side (after undoing a mirrored input)
    };
    // How a camera is fed: input slot 0-3 and orientation (none, rot180, flip_h, flip_v, rot90cw, rot90ccw).
    struct Feed {
        int slot = 0;
        std::string orient = "none";
        // Directions to try for the landmark crop (degrees, 0 = fingers up in the image), most likely first. The
        // detector gives no direction; on the recording hands mostly pointed down-ish in these cameras.
        std::vector<float> turns_deg = {180, 90, 270, 0};
    };

    bool load(const std::string& path, int threads, std::string& error);
    bool loaded() const { return loaded_; }
    // Best feed per Frame camera (dev/det_order_search.py); unknown cameras: slot 0, as is.
    static Feed feed_for(const std::string& camera);
    // One camera alone. min_score: Meta's runtime uses 0.6.
    std::vector<Found> find(const Image& img, const Feed& feed, float min_score);
    // Several cameras in one pass, each in its own slot (one camera per slot; later ones sharing a slot are skipped
    // and get no result). The pass costs the same as one camera. On our recording a pass with both slam cameras
    // found 76% of visible hands vs 67% / 46% for each alone, though a hand almost never shows in both slots at once.
    struct View {
        const Image* img = nullptr;
        Feed feed;
    };
    std::vector<std::vector<Found>> find_multi(const std::vector<View>& views, float min_score);
    double last_ms = 0;

private:
    OrtSession session_;
    Tensor in_, xy_, size_, score_;
    bool loaded_ = false;
};

}  // namespace fht::mediapipe
