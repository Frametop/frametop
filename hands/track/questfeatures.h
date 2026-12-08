// Research only: the Quest hand model's image backbone on the NPU. When ft-npud serves it (npu/install.sh install
// --quest: npu/quest/quest_serve.py, heads file version 4), each 96 x 96 view goes to the DSP, up to
// NpuClient::kMaxCrops in one request, and Meta's (60, 4, 4) features come back for the model's heads, which
// QuestHands runs on the CPU (track/questhands.h). It shares ft-npud's connection with the other NPU backends
// (NpuSession), which step aside while the daemon serves the backbone.
#pragma once

#include "npusession.h"

#include <cstdint>

class QuestFeatures {
public:
    static constexpr int kCrop = 96, kC = 60, kH = 4, kW = 4, kFloats = kC * kH * kW;
    // backbone_id: the first 8 bytes of the conversion's backbone id (hands/quest/convert.py's
    // quest_backbone.id), which the daemon's must equal, so the heads read features of their own backbone
    QuestFeatures(NpuSession &session, uint64_t backbone_id, int feat_c = kC, int feat_h = kH, int feat_w = kW)
        : s_(session), id_(backbone_id), feat_c_(feat_c), feat_h_(feat_h), feat_w_(feat_w) {}
    int feat_c() const { return feat_c_; }
    int feat_h() const { return feat_h_; }
    int feat_w() const { return feat_w_; }
    size_t floats() const { return size_t(feat_c_) * size_t(feat_h_) * size_t(feat_w_); }
    // Connected to ft-npud serving this backbone. Tries to connect when it isn't (at most every
    // NpuSession::kRetrySeconds); says once why it can't use it.
    bool ready();
    // Why the connected daemon's graph isn't this backbone ("serves the landmark model", ...), or null when it is.
    // Reads the heads ensure() last loaded; says nothing.
    const char *refusal() const;
    // The i-th view's slot: kCrop x kCrop gray bytes, row by row, written before run().
    uint8_t *crop(int i) { return s_.client().crop(i); }
    // n views in (n <= NpuClient::kMaxCrops), features(i) out; false (the session counts the failure) when the
    // request fails. crop_ms: the time spent writing the slots, for times.
    bool run(int n, double crop_ms);
    const float *features(int i) const { return reinterpret_cast<const float *>(s_.client().output(i)); }
    NpuTimes times;

private:
    NpuSession &s_;
    uint64_t id_;
    int feat_c_, feat_h_, feat_w_;
    int refused_ = -1;   // the connection last refused, so it says so once a connection
};

// The backbone id a model folder's quest_backbone.id holds (64 hex digits): its first 8 bytes as NpuHeads'
// backbone_id reads them. False if the file is missing or malformed.
bool read_backbone_id(const std::string &path, uint64_t &id);
