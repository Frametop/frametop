// The desks a keyboard was placed on, kept across restarts: ~/.config/frametop-desks.txt, a line each,
//   UNIVERSE  X Y Z  XX XZ
// UNIVERSE is SteamVR's id for the room's map; X Y Z the keyboard's origin in it (raw tracking space, metres) and XX XZ its
// x axis on the floor.
#pragma once

#include "board.h"

#include <cstdint>
#include <string>
#include <vector>

namespace desk {

class Places {
public:
    explicit Places(std::string path) : path_(std::move(path)) {}
    void load();
    // B is the desk's keyboard now, in place of any within kSameDesk of it.
    void remember(uint64_t universe, const Board &b);
    bool forget(uint64_t universe, Vec3 near);   // the desk there; false: none
    std::vector<Board> in(uint64_t universe) const;
    static constexpr float kSameDesk = 0.7f;   // metres
    static std::string line(uint64_t universe, const Board &b);
    static bool parse(const std::string &line, uint64_t &universe, Board &b);

private:
    void save() const;
    struct Desk {
        uint64_t universe;
        Board board;
    };
    std::string path_;
    std::vector<Desk> desks_;   // the oldest first, at most kMost
    static constexpr size_t kMost = 16;
};

}  // namespace desk
