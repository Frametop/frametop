// The colour lens corrections handlensfit.h applied, kept across restarts:
// $XDG_STATE_HOME/frametop/hands/colour-lens-fit (~/.local/state/... without it).
//
//   colour-lens-fit-1
//   module SERIAL
//   pair passthrough_left slam_left AX AY [PX PY]
//
// A pair's correction is kept as angles (its pixels over the lens's focal lengths), so it holds
// at another picture size; [PX PY] is the one before it, for a rollback. The file belongs to one
// colour module (its serial, as XRService's calibration history names it): another module's is
// left alone. Apply writes it when a correction changes, and so does a refreshed lens place
// (LensFit::Rebased) when one is applied; `camera lensfit reset` removes this module's.
#pragma once

#include "handlensfit.h"

#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace lensfit {

inline std::string FilePath() {
    const char *state = std::getenv("XDG_STATE_HOME"), *home = std::getenv("HOME");
    const std::string dir = state && *state ? state : std::string(home ? home : "") + "/.local/state";
    return dir + "/frametop/hands/colour-lens-fit";
}

struct Saved {
    std::string rgb, ir;
    V2 angle{}, previous{};
    bool hasPrevious = false;
};

// The module `path` is for ("": no file, or not one of these).
inline std::string ModuleOf(const std::string &path) {
    std::ifstream in(path);
    std::string line, tag, module;
    if (!std::getline(in, line) || line != "colour-lens-fit-1" || !std::getline(in, line)) return {};
    std::istringstream head(line);
    return head >> tag >> module && tag == "module" ? module : std::string();
}

// The pairs in `path` for module `serial`; empty when it's missing, another module's or unreadable.
inline std::vector<Saved> ReadFile(const std::string &path, const std::string &serial) {
    std::ifstream in(path);
    std::string line, tag;
    std::vector<Saved> out;
    if (!std::getline(in, line) || line != "colour-lens-fit-1") return {};
    if (!std::getline(in, line)) return {};
    std::istringstream head(line);
    std::string module;
    if (!(head >> tag >> module) || tag != "module" || module != serial) return {};
    // A fit applies at most kMaxDeg; XRService refreshing a lens's place can move it past that
    // (Lenses::Rebase), so a file holds up to twice it. A pair further off than that is left out,
    // not the file: the others still hold.
    const double limit = 2 * kMaxDeg * M_PI / 180;
    while (std::getline(in, line)) {
        std::istringstream l(line);
        Saved s;
        if (!(l >> tag >> s.rgb >> s.ir >> s.angle[0] >> s.angle[1]) || tag != "pair") return {};
        s.hasPrevious = bool(l >> s.previous[0] >> s.previous[1]);
        bool fits = true;
        for (double v : {s.angle[0], s.angle[1], s.previous[0], s.previous[1]})
            if (!std::isfinite(v)) return {};
            else fits = fits && std::fabs(v) <= limit;
        if (fits) out.push_back(s);
    }
    return out;
}

// Replaces `path` whole (a temporary file and a rename). An empty list removes it.
inline bool WriteFile(const std::string &path, const std::string &serial, const std::vector<Saved> &pairs) {
    if (pairs.empty()) return std::remove(path.c_str()) == 0 || errno == ENOENT;
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
    if (ec || serial.empty() || serial.find_first_of(" \t\n") != std::string::npos) return false;
    std::string tmp = path + ".XXXXXX";
    const int fd = mkstemp(tmp.data());
    if (fd < 0) return false;
    bool ok = dprintf(fd, "colour-lens-fit-1\nmodule %s\n", serial.c_str()) > 0;
    for (const Saved &s : pairs) {
        ok = ok && dprintf(fd, "pair %s %s %.8f %.8f", s.rgb.c_str(), s.ir.c_str(), s.angle[0], s.angle[1]) > 0;
        if (s.hasPrevious) ok = ok && dprintf(fd, " %.8f %.8f", s.previous[0], s.previous[1]) > 0;
        ok = ok && dprintf(fd, "\n") > 0;
    }
    if (!close(fd) && ok && !rename(tmp.c_str(), path.c_str())) return true;
    unlink(tmp.c_str());
    return false;
}

}  // namespace lensfit
