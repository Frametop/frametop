// The runs of Meta's Quest hand model whose points were used, as the model gave them (QuestHands::Run): what
// ft-handreplay --quest-runs writes and ft-questtune reads. "FHQRUN01", then a record a run, little-endian as the
// Frame: int64 t_ns, int32 id, int32 right, float angles[22], double wrist[16] (row-major), float sigma[21],
// double scale.
#pragma once

#include "questhands.h"

#include <cstdio>
#include <cstring>
#include <vector>

namespace questruns {

constexpr char kMagic[9] = "FHQRUN01";

inline void write_header(FILE *f) { std::fwrite(kMagic, 1, 8, f); }

inline void write(FILE *f, const QuestHands::Run &r) {
    const int64_t t = r.t_ns;
    const int32_t id = r.id, right = r.right;
    std::fwrite(&t, sizeof t, 1, f);
    std::fwrite(&id, sizeof id, 1, f);
    std::fwrite(&right, sizeof right, 1, f);
    std::fwrite(r.angles.data(), sizeof(float), r.angles.size(), f);
    std::fwrite(r.wrist.m, sizeof(double), 16, f);
    std::fwrite(r.sigma, sizeof(float), 21, f);
    std::fwrite(&r.scale, sizeof r.scale, 1, f);
}

// Every run in PATH, in order; false if it isn't such a file.
inline bool read(const char *path, std::vector<QuestHands::Run> &out) {
    FILE *f = std::fopen(path, "rb");
    if (!f) return false;
    char magic[8];
    bool ok = std::fread(magic, 1, 8, f) == 8 && std::memcmp(magic, kMagic, 8) == 0;
    while (ok) {
        QuestHands::Run r;
        int64_t t;
        int32_t id, right;
        if (std::fread(&t, sizeof t, 1, f) != 1) break;
        ok = std::fread(&id, sizeof id, 1, f) == 1 && std::fread(&right, sizeof right, 1, f) == 1 &&
             std::fread(r.angles.data(), sizeof(float), r.angles.size(), f) == r.angles.size() &&
             std::fread(r.wrist.m, sizeof(double), 16, f) == 16 && std::fread(r.sigma, sizeof(float), 21, f) == 21 &&
             std::fread(&r.scale, sizeof r.scale, 1, f) == 1;
        r.t_ns = t, r.id = id, r.right = right != 0;
        if (ok) out.push_back(r);
    }
    std::fclose(f);
    return ok;
}

}  // namespace questruns
