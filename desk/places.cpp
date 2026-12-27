#include "places.h"

#include <algorithm>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <fstream>

#include <sys/stat.h>

namespace desk {

std::string Places::line(uint64_t universe, const Board &b) {
    char s[160];
    std::snprintf(s, sizeof s, "%" PRIu64 " %.4f %.4f %.4f %.5f %.5f", universe, double(b.origin.x), double(b.origin.y),
                  double(b.origin.z), double(b.x.x), double(b.x.z));
    return s;
}

bool Places::parse(const std::string &line, uint64_t &universe, Board &b) {
    double x, y, z, xx, xz;
    if (std::sscanf(line.c_str(), "%" SCNu64 " %lf %lf %lf %lf %lf", &universe, &x, &y, &z, &xx, &xz) != 6) return false;
    for (const double v : {x, y, z}) if (!std::isfinite(v) || std::fabs(v) > 100) return false;
    if (!(std::fabs(std::hypot(xx, xz) - 1) < 0.01)) return false;
    b = Board::level({float(x), float(y), float(z)}, {float(xx), 0, float(xz)});
    return true;
}

void Places::load() {
    desks_.clear();
    std::ifstream in(path_);
    Desk d{};
    for (std::string s; std::getline(in, s) && desks_.size() < kMost;)
        if (parse(s, d.universe, d.board)) desks_.push_back(d);
}

void Places::save() const {
    const std::string part = path_ + ".part";
    {
        std::ofstream out(part, std::ios::trunc);
        for (const Desk &d : desks_) out << line(d.universe, d.board) << "\n";
        if (!out.flush()) return void(std::fprintf(stderr, "ft-deskkeys: can't write %s\n", part.c_str()));
    }
    chmod(part.c_str(), 0600);
    if (std::rename(part.c_str(), path_.c_str()) != 0) std::perror(path_.c_str());
}

bool Places::forget(uint64_t universe, Vec3 near) {
    const auto gone = std::remove_if(desks_.begin(), desks_.end(), [&](const Desk &d) {
        return d.universe == universe && length(d.board.origin - near) < kSameDesk;
    });
    if (gone == desks_.end()) return false;
    desks_.erase(gone, desks_.end());
    save();
    return true;
}

void Places::remember(uint64_t universe, const Board &b) {
    const auto gone = std::remove_if(desks_.begin(), desks_.end(), [&](const Desk &d) {
        return d.universe == universe && length(d.board.origin - b.origin) < kSameDesk;
    });
    desks_.erase(gone, desks_.end());
    desks_.push_back({universe, b});
    if (desks_.size() > kMost) desks_.erase(desks_.begin());
    save();
}

std::vector<Board> Places::in(uint64_t universe) const {
    std::vector<Board> out;
    for (const Desk &d : desks_)
        if (d.universe == universe) out.push_back(d.board);
    return out;
}

}  // namespace desk
