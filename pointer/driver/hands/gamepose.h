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
// A plain decimal, as ft_game_poses._DECIMAL takes them: [+-] digits [. digits], or [+-] . digits, with
// at most 15 whole digits (a double holds them exactly, so both sides read one alike). No
// exponent, hex or locale (strtod's decimal point follows LC_NUMERIC), so both sides read a line alike.
inline bool Number(const std::string &s, double *out) {
    size_t i = 0;
    const bool minus = i < s.size() && s[i] == '-';
    if (i < s.size() && (s[i] == '-' || s[i] == '+')) ++i;
    double whole = 0, part = 0, scale = 1;
    int digits = 0;
    int whole_digits = 0;
    for (; i < s.size() && s[i] >= '0' && s[i] <= '9'; ++i, ++digits, ++whole_digits) whole = whole * 10 + (s[i] - '0');
    if (whole_digits > 15) return false;
    if (i < s.size() && s[i] == '.') {
        // (past 17 places a digit can't change a double: 330 of them would make part and scale inf)
        ++i;
        for (int n = 0; i < s.size() && s[i] >= '0' && s[i] <= '9'; ++i, ++digits, ++n)
            if (n < 17) part = part * 10 + (s[i] - '0'), scale *= 10;
    }
    if (i != s.size() || digits == 0) return false;
    const double v = whole + part / scale;
    if (!std::isfinite(v)) return false;
    *out = minus ? -v : v;
    return true;
}
// An app key as ft_game_poses.app_key_ok takes one: printable ASCII, no spaces, not a comment.
inline bool KeyOk(const std::string &key) {
    if (key.empty() || key[0] == '#') return false;
    for (const char c : key)
        if (c < '!' || c > '~') return false;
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
    if (!gamepose_detail::KeyOk(key)) return out;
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
    const std::string key = text.substr(0, text.find_first_of("\t\n"));
    return gamepose_detail::KeyOk(key) ? key : std::string();
}

// The pose in use: the game's, read again when the game or the file changes.
class GamePoseWatch {
public:
    // inGame: a VR game runs (the relay's in-game). True when the pose in use changed.
    bool Check(const std::string &appPath, const std::string &posesPath, bool inGame) {
        const std::string key = inGame ? GameAppKey(Read(appPath)) : std::string();
        struct stat st;
        const bool there = stat(posesPath.c_str(), &st) == 0;
        // (the inode too: each write is a rename, so a rewrite within one clock tick at the same size
        // still shows)
        const int64_t mtime = there ? int64_t(st.st_mtim.tv_sec) * 1000000000 + st.st_mtim.tv_nsec : 0;
        const off_t size = there ? st.st_size : -2;
        const ino_t ino = there ? st.st_ino : 0;
        if (key == key_ && mtime == mtime_ && size == size_ && ino == ino_) return false;
        key_ = key, mtime_ = mtime, size_ = size, ino_ = ino;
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
    ino_t ino_ = 0;
    GamePose pose_;
};

}  // namespace fthand
