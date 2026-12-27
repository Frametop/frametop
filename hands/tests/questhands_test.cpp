// keep_points (track/questhands.h): the grace period a hand Meta's model leads gets through doubtful runs; and
// publish_hand: while the model leads, only its hands are published; and source_runtime: a source install's
// ONNX Runtime, Frametop Voice's build/venv in ft-hands' own tree.
//   build/questhands-test
#include "../track/deskpub.h"
#include "../track/questhands.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

static int failures = 0;
#define CHECK(c, ...)                                                                \
    do {                                                                             \
        if (!(c)) std::printf("FAIL %s:%d: ", __FILE__, __LINE__), std::printf(__VA_ARGS__), std::printf("\n"), ++failures; \
    } while (0)

int main() {
    {   // a led hand keeps its points through GRACE doubtful runs in a row, then goes back
        int doubted = 0;
        CHECK(keep_points(false, true, true, 2, doubted) && doubted == 1, "first doubtful run");
        CHECK(keep_points(false, true, true, 2, doubted) && doubted == 2, "second doubtful run");
        CHECK(!keep_points(false, true, true, 2, doubted) && doubted == 0, "a third in a row hands it back");
    }
    {   // a sure run starts the count again
        int doubted = 0;
        keep_points(false, true, true, 2, doubted);
        keep_points(false, true, true, 2, doubted);
        CHECK(keep_points(true, true, true, 2, doubted) && doubted == 0, "a sure run resets the count");
        CHECK(keep_points(false, true, true, 2, doubted) && doubted == 1, "doubtful again after a sure run");
    }
    {   // no grace for a hand the model says is gone, or one it didn't lead, or with grace 0
        int doubted = 0;
        CHECK(!keep_points(false, false, true, 2, doubted), "existence below Meta's gate");
        CHECK(!keep_points(false, true, false, 2, doubted), "a hand it didn't lead (a takeover's first run)");
        CHECK(!keep_points(false, true, true, 0, doubted), "grace 0: unsure is unsure");
        CHECK(keep_points(true, true, false, 2, doubted), "a sure run is used whether or not it led");
    }
    {   // publish_hand: Frametop's own hands while the model leads only with the fallback
        CHECK(publish_hand(true, true, false), "a hand the model has goes out");
        CHECK(!publish_hand(true, false, false), "one it let go of (or hasn't taken yet) is held back");
        CHECK(publish_hand(true, false, true), "HANDS_QUEST_FALLBACK=1 publishes it from Frametop's models");
        CHECK(publish_hand(false, false, false), "HANDS_ENGINE=frametop: every hand goes out");
    }
    {   // source_runtime: the Voice venv's libonnxruntime.so in the tree ft-hands was built in, through a symlink too
        namespace fs = std::filesystem;
        char tmpl[] = "/tmp/questhands-test-XXXXXX";
        const fs::path tree = mkdtemp(tmpl) ? fs::path(tmpl) : fs::path();
        CHECK(!tree.empty(), "a temporary tree");
        const fs::path exe = tree / "hands" / "build" / "ft-hands";
        const fs::path lib = tree / "voice/build/venv/lib/python3.14/site-packages/sherpa_onnx/lib/libonnxruntime.so";
        fs::create_directories(exe.parent_path());
        std::ofstream(exe.string()) << "";
        CHECK(QuestHands::source_runtime(exe.string()).empty(), "no Voice built: none");
        fs::create_directories(lib.parent_path());
        std::ofstream(lib.string()) << "";
        CHECK(QuestHands::source_runtime(exe.string()) == lib.string(), "Voice's: %s",
              QuestHands::source_runtime(exe.string()).c_str());
        fs::create_symlink(exe, tree / "link");
        CHECK(QuestHands::source_runtime((tree / "link").string()) == lib.string(), "found through a symlink to ft-hands");
        CHECK(QuestHands::source_runtime((tree / "voice").string()).empty(), "not ft-hands: none");
        CHECK(QuestHands::source_runtime((tree / "nothing").string()).empty(), "no such file: none");
        fs::remove_all(tree);
    }
    {   // DeskPublisher: one hand a side, the surer one, with its points and features
        QuestHands::Seen weak, sure, left;
        weak.id = 4, weak.right = true, weak.confidence = 0.6f, weak.features.assign(128, 1.0f);
        sure.id = 5, sure.right = true, sure.confidence = 0.9f, sure.pts[20] = {0.1, 0.2, 0.3}, sure.features.assign(128, 2.0f);
        left.id = 6, left.confidence = 0;   // unsure, and from a model without image features
        fh_desk_t out{};
        DeskPublisher::fill({weak, sure, left}, 77, out);
        CHECK(out.nhands == 2 && out.capture_ns == 77, "two hands, got %u", out.nhands);
        CHECK(out.hands[0].id == 6 && !(out.hands[0].flags & FH_DESK_RIGHT) && out.hands[0].features[0] == 0, "the left hand");
        CHECK(out.hands[1].id == 5 && (out.hands[1].flags & FH_DESK_RIGHT) && out.hands[1].features[127] == 2.0f &&
                  out.hands[1].pts[20][2] == 0.3f,
              "the surer right hand");
        DeskPublisher::fill({}, 78, out);
        CHECK(out.nhands == 0 && out.hands[1].id == 0, "no hands: none left behind");
    }
    if (failures) return std::printf("%d failures\n", failures), 1;
    std::printf("questhands: ok\n");
    return 0;
}
