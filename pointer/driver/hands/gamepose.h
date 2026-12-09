// Each VR game's own hand pose: a trim for each hand that replaces frametop.conf's HANDS_GAME_* while
// that game runs (user, 2026-12-09). conf/ft_game_poses.py owns the file's format and says what it
// means; this reads it the same way. The pointer helper names the game in
// $XDG_RUNTIME_DIR/frametop-hands/game-app ("APPKEY\tNAME"), the relay's game keys and Frametop
// Settings write ~/.config/frametop/hand-game-poses.conf. The parsing is plain C++ with no OpenVR,
// so pointer/tests/handskeleton-test.cpp checks it offline.
#pragma once

#include "heldpose.h"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <sys/stat.h>

namespace fthand {

struct GamePose {
    bool found = false;   // the game has a line: its trims replace the global one
    PoseTrim hand[2];     // left, right
    bool operator==(const GamePose &o) const { return found == o.found && hand[0] == o.hand[0] && hand[1] == o.hand[1]; }
    bool operator!=(const GamePose &o) const { return !(*this == o); }
};

namespace gamepose_detail {
inline bool Number(const std::string &s, double *out) {
    char *end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    if (s.empty() || *end || !std::isfinite(v)) return false;
    *out = v;
    return true;
}
inline double Limit(double v, double far) { return v < -far ? -far : v > far ? far : v; }
inline bool Trim(std::istringstream &in, PoseTrim *t) {
    double v[6];
    std::string w;
    for (int i = 0; i < 6; ++i)
        if (!(in >> w) || !Number(w, &v[i])) return false;
    *t = {Limit(v[0], 180), Limit(v[1], 180), Limit(v[2], 180), Limit(v[3], 200), Limit(v[4], 200), Limit(v[5], 200)};
    return true;
}
}  // namespace gamepose_detail

// The game's line in the file's text (ft_game_poses.parse: the last one for it wins), or found false.
inline GamePose FindGamePose(const std::string &text, const std::string &key) {
    GamePose out;
    if (key.empty()) return out;
    std::istringstream lines(text);
    std::string line, word;
    while (std::getline(lines, line)) {
        std::istringstream in(line);
        if (!(in >> word) || word != key) continue;
        GamePose p;
        if (!(in >> word) || word != "L" || !gamepose_detail::Trim(in, &p.hand[0])) continue;
        if (!(in >> word) || word != "R" || !gamepose_detail::Trim(in, &p.hand[1])) continue;
        p.found = true;
        out = p;
    }
    return out;
}

// The app key in the helper's game-app file's text: its first line, up to a tab.
inline std::string GameAppKey(const std::string &text) {
    const size_t end = text.find_first_of("\t\n");
    std::string key = text.substr(0, end);
    if (key.empty() || key[0] == '#' || key.find_first_of(" \r") != std::string::npos) return {};
    return key;
}

// The pose in use: the game's, read again when the game or the file changes.
class GamePoseWatch {
public:
    // inGame: a VR game runs (the relay's in-game). True when the pose in use changed.
    bool Check(const std::string &appPath, const std::string &posesPath, bool inGame) {
        const std::string key = inGame ? GameAppKey(Read(appPath)) : std::string();
        struct stat st;
        const bool there = stat(posesPath.c_str(), &st) == 0;
        const int64_t mtime = there ? int64_t(st.st_mtim.tv_sec) * 1000000000 + st.st_mtim.tv_nsec : 0;
        const off_t size = there ? st.st_size : -2;
        if (key == key_ && mtime == mtime_ && size == size_) return false;
        key_ = key, mtime_ = mtime, size_ = size;
        const GamePose pose = key.empty() || !there ? GamePose() : FindGamePose(Read(posesPath), key);
        if (pose == pose_) return false;
        pose_ = pose;
        return true;
    }
    const GamePose &pose() const { return pose_; }
    const std::string &key() const { return key_; }

private:
    static std::string Read(const std::string &path) {
        std::ifstream f(path);
        std::stringstream ss;
        ss << f.rdbuf();
        return ss.str();
    }
    std::string key_;
    int64_t mtime_ = -1;
    off_t size_ = -1;
    GamePose pose_;
};

}  // namespace fthand
