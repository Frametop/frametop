#include "questfeatures.h"

#include <chrono>
#include <cstdio>
#include <fstream>

const char *QuestFeatures::refusal() const {
    const NpuHeads &h = s_.heads();
    return !h.backbone                                                                   ? "serves the landmark model"
           : h.backbone_id != id_                                                        ? "serves another conversion's backbone"
           : h.crop != kCrop || h.feat_c != feat_c_ || h.feat_h != feat_h_ || h.feat_w != feat_w_
                                                                                         ? "serves another backbone shape"
                                                                                         : nullptr;
}

bool QuestFeatures::ready() {
    if (!s_.ensure()) return false;
    const char *why = refusal();
    if (!why) return true;
    if (refused_ != s_.connection())
        std::fprintf(stderr, "ft-hands: quest model: ft-npud %s (graph %08x); its backbone runs on the CPU%s\n", why,
                     s_.heads().graph_id, s_.heads().backbone ? "" : " (npu/install.sh install --quest serves it)");
    refused_ = s_.connection();
    return false;
}

bool QuestFeatures::run(int n, double crop_ms) {
    if (n < 1 || n > NpuClient::kMaxCrops) return false;
    NpuClient &cl = s_.client();
    const auto t0 = std::chrono::steady_clock::now();
    std::string e;
    if (!cl.run(n, NpuSession::kTimeoutMs, e)) return s_.fail(e), false;
    times.add(crop_ms, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(), cl);
    return true;
}

bool read_backbone_id(const std::string &path, uint64_t &id) {
    std::ifstream f(path);
    std::string hex;
    if (!(f >> hex) || hex.size() != 64) return false;
    id = 0;
    for (int i = 0; i < 8; ++i) {
        unsigned b = 0;
        if (std::sscanf(hex.c_str() + 2 * i, "%2x", &b) != 1) return false;
        id |= uint64_t(b) << (8 * i);
    }
    return hex.find_first_not_of("0123456789abcdef") == std::string::npos;
}
