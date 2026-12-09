// Which VR game runs, for each game's own hand pose (conf/ft_game_poses.py): the helper writes
// $XDG_RUNTIME_DIR/frametop-hands/game-app ("APPKEY\tNAME\n") while a VR game on the Frame is
// SteamVR's scene app, and removes it otherwise. The ft_pointer driver (pointer/driver/hands/gamepose.h)
// and the input relay's game keys (input/game_pose_keys.py) read it, only while the relay says a game
// runs (in-game), so one a helper left behind does nothing. Written whole (aside, then renamed over).
#pragma once

#include <cerrno>
#include <cstdio>
#include <string>
#include <sys/stat.h>

namespace gameapp {

// The file's text for a game, "" for none. A name's tabs and line breaks become spaces.
inline std::string Text(const std::string &key, const std::string &name) {
    if (key.empty()) return {};
    std::string clean = name;
    for (char &c : clean)
        if (c == '\t' || c == '\n' || c == '\r') c = ' ';
    return key + "\t" + clean + "\n";
}

// Puts text at path (removes the file for ""); false when that failed.
inline bool Write(const std::string &path, const std::string &text) {
    if (text.empty()) return std::remove(path.c_str()) == 0 || errno == ENOENT;
    const size_t slash = path.rfind('/');
    if (slash != std::string::npos) mkdir(path.substr(0, slash).c_str(), 0700);
    const std::string tmp = path + ".new";
    FILE *f = std::fopen(tmp.c_str(), "w");
    if (!f) return false;
    std::fputs(text.c_str(), f);
    if (std::fclose(f) != 0) return false;
    return std::rename(tmp.c_str(), path.c_str()) == 0;
}

}  // namespace gameapp
