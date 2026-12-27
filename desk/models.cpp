#include "models.h"

#include "../conf/ft_conf.h"
#include "../hands/track/ortrun.h"

#include <algorithm>
#include <memory>

#include <glob.h>
#include <limits.h>
#include <stdlib.h>
#include <unistd.h>

namespace desk {

namespace {
// DIR's NAME_int8.onnx (half the time of the other), or NAME.onnx.
std::shared_ptr<OrtModel> load(const std::string &dir, const std::string &name, std::string &err) {
    std::string path = dir + "/" + name + "_int8.onnx";
    if (access(path.c_str(), R_OK) != 0) path = dir + "/" + name + ".onnx";
    if (access(path.c_str(), R_OK) != 0) return err = dir + ": no " + name + " model", nullptr;
    auto net = std::make_shared<OrtModel>();
    if (!net->load(path, 1, err)) return nullptr;
    return net;
}
}  // namespace

std::string find_runtime() {
    const std::string set = ft_conf::Setting("HANDS_QUEST_ORT", "");
    if (!set.empty()) return set;
    std::vector<std::string> trees = {"/opt/frametop"};
    char exe[PATH_MAX];
    if (realpath("/proc/self/exe", exe)) {   // TREE/desk/build/ft-deskkeys
        std::string tree = exe;
        for (int up = 0; up < 3; ++up) tree.erase(std::min(tree.size(), tree.rfind('/')));
        trees.push_back(tree + "/voice/build");
    }
    for (const std::string &tree : trees) {
        glob_t g{};
        const bool any = glob((tree + "/venv/lib/python3*/site-packages/sherpa_onnx/lib/libonnxruntime.so").c_str(), 0, nullptr, &g) == 0;
        const std::string found = any && g.gl_pathc ? g.gl_pathv[g.gl_pathc - 1] : "";
        globfree(&g);
        if (!found.empty()) return found;
    }
    return "";
}

KeyReader::Model load_typing(const std::string &dir, std::string &err) {
    constexpr int kLayers = 5, kHeads = 8, kWidth = 48;
    const std::vector<int64_t> cache = {kLayers, 2, kHeads, KeyReader::kContext, kWidth};
    const auto net = load(dir, "skb_v32", err);
    if (!net) return {};
    if (net->input_shape("k_cache") != cache || !net->has_output("vocab_logits") || !net->has_output("new_k")) {
        err = dir + ": its skb_v32 isn't the typing model this reads";
        return {};
    }
    return [net, cache](const float *feat, const float *lat, float *out, KeyReader::State &st) {
        Tensor f{"hand_features", {1, 2, KeyReader::kPerHand}, std::vector<float>(feat, feat + 2 * KeyReader::kPerHand)};
        Tensor l{"latent", {1, 2, kFeatures}, std::vector<float>(lat, lat + 2 * kFeatures)};
        // the state is lent to the inputs, not copied (2.5 MB a frame)
        Tensor k{"k_cache", cache, std::move(st.k)}, v{"v_cache", cache, std::move(st.v)},
            c{"conv_state", {kLayers, 1, 2, 384, 6}, std::move(st.conv)};
        Tensor keys{"vocab_logits", {}, {}}, mods{"modifier_logits", {}, {}}, nk{"new_k", {}, {}}, nv{"new_v", {}, {}},
            nc{"new_conv_state", {}, {}};
        std::string e;
        constexpr size_t kRow = kLayers * 2 * kHeads * kWidth;
        const bool ok = net->run({&f, &l, &k, &v, &c}, {&keys, &mods, &nk, &nv, &nc}, e) &&
                        keys.data.size() == KeyReader::kSymbols && mods.data.size() == 2 * KeyReader::kModifiers &&
                        nk.data.size() == kRow && nv.data.size() == kRow && nc.data.size() == c.data.size();
        st.k = std::move(k.data), st.v = std::move(v.data), st.conv = std::move(ok ? nc.data : c.data);
        if (!ok) return false;
        std::copy(keys.data.begin(), keys.data.end(), out);
        std::copy(mods.data.begin(), mods.data.end(), out + KeyReader::kSymbols);
        for (size_t i = 0; i < kRow / kWidth; ++i) {
            const size_t to = (i * KeyReader::kContext + static_cast<size_t>(st.next)) * kWidth;
            std::copy_n(&nk.data[i * kWidth], kWidth, &st.k[to]);
            std::copy_n(&nv.data[i * kWidth], kWidth, &st.v[to]);
        }
        st.next = (st.next + 1) % KeyReader::kContext;
        return true;
    };
}

TouchReader::Model load_touchpad(const std::string &dir, std::string &err) {
    const auto net = load(dir, "stp_v32", err);
    if (!net) return {};
    if (!net->has_output("fingers") || !net->has_output("new_conv_state")) {
        err = dir + ": its stp_v32 isn't the touchpad model this reads";
        return {};
    }
    return [net](const float *in, float *out, TouchReader::State &st) {
        constexpr int D = TouchReader::kTouchDigits;
        Tensor f{"feature", {1, TouchReader::kInput}, std::vector<float>(in, in + TouchReader::kInput)};
        Tensor lt{"last_tip", {1, D, 3}, st.last_tip}, lw{"last_wrist", {1, 3}, st.last_wrist}, k{"k_cache", {6, 1, 31, 128}, st.k},
            v{"v_cache", {6, 1, 31, 128}, st.v}, c{"conv_state", {6, 1, 128, 15}, st.conv};
        Tensor o{"fingers", {}, {}}, nt{"new_last_tip", {}, {}}, nw{"new_last_wrist", {}, {}}, nk{"new_k_cache", {}, {}},
            nv{"new_v_cache", {}, {}}, nc{"new_conv_state", {}, {}};
        std::string e;
        if (!net->run({&f, &lt, &lw, &k, &v, &c}, {&o, &nt, &nw, &nk, &nv, &nc}, e) || o.data.size() != D * 5) return false;
        std::copy(o.data.begin(), o.data.end(), out);
        st.last_tip = std::move(nt.data), st.last_wrist = std::move(nw.data);
        st.k = std::move(nk.data), st.v = std::move(nv.data), st.conv = std::move(nc.data);
        return true;
    };
}

}  // namespace desk
