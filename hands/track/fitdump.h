// The skeleton fit's inputs from a recording, as a file: ft-handreplay --fit-dump FILE writes one
// record per hand per processed set (what the tracker measured: skel::Obs), and ft-fitreplay
// runs the fit again from it in seconds, without the cameras' images or the models. The tracker
// steers by its measured landmarks, never by the fit, so a fit run from the file is the fit the
// replay would have run.
//
// Layout (native endian, this machine's doubles): Header, then ncams Cam (the calibration's
// cameras, for naming an Obs's camera centres), then records to the end of the file.
#pragma once

#include "skeleton.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <type_traits>
#include <vector>

namespace fitdump {

constexpr char kMagic[8] = {'F', 'T', 'F', 'I', 'T', 'D', '0', '1'};

struct Header {
    char magic[8];
    uint32_t rec_size, ncams;
};

struct Cam {
    char name[32];
    double origin[3];   // head frame, m
};

struct Rec {
    int32_t id;         // the tracker's hand id
    int32_t reserved;
    skel::Obs obs;
};

static_assert(std::is_trivially_copyable<Rec>::value, "written as bytes");
static_assert(sizeof(skel::Obs) == 840 && sizeof(Rec) == 848, "the file's record: bump kMagic with it");

class Writer {
public:
    ~Writer() { close(); }
    bool open(const std::string &path, const std::vector<Cam> &cams) {
        f_ = std::fopen(path.c_str(), "wb");
        if (!f_) return false;
        Header h{};
        std::memcpy(h.magic, kMagic, 8);
        h.rec_size = sizeof(Rec), h.ncams = uint32_t(cams.size());
        std::fwrite(&h, sizeof h, 1, f_);
        if (!cams.empty()) std::fwrite(cams.data(), sizeof(Cam), cams.size(), f_);
        return true;
    }
    explicit operator bool() const { return f_ != nullptr; }
    void add(int id, const skel::Obs &o) {
        Rec r{};
        r.id = id, r.obs = o;
        std::fwrite(&r, sizeof r, 1, f_);
    }
    void close() {
        if (f_) std::fclose(f_);
        f_ = nullptr;
    }

private:
    FILE *f_ = nullptr;
};

struct File {
    std::vector<Cam> cams;
    std::vector<Rec> recs;   // in the order the tracker fitted them

    bool load(const std::string &path, std::string &err) {
        FILE *f = std::fopen(path.c_str(), "rb");
        if (!f) return err = "can't open it", false;
        Header h{};
        bool ok = std::fread(&h, sizeof h, 1, f) == 1 && !std::memcmp(h.magic, kMagic, 8) && h.rec_size == sizeof(Rec) && h.ncams <= 64;
        if (ok) {
            cams.resize(h.ncams);
            ok = h.ncams == 0 || std::fread(cams.data(), sizeof(Cam), h.ncams, f) == h.ncams;
        }
        if (ok) {
            Rec r;
            while (std::fread(&r, sizeof r, 1, f) == 1) recs.push_back(r);
        }
        std::fclose(f);
        if (!ok) err = "not a fit dump this build reads (FTFITD01)";
        return ok;
    }
    // The camera whose centre this is (-1: none within 1 mm).
    int cam(const V3 &origin) const {
        for (size_t c = 0; c < cams.size(); ++c) {
            const V3 o{cams[c].origin[0], cams[c].origin[1], cams[c].origin[2]};
            if (norm(o - origin) < 1e-3) return int(c);
        }
        return -1;
    }
};

}   // namespace fitdump
