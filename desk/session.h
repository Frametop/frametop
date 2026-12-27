// When the desk keyboard is there and which hand does what on it: it opens as both hands come to rest at a desk it was
// placed on, closes after they've been away a while, and each hand types, uses the touchpad, holds the handle or is
// somewhere else. No SteamVR, sockets or drawing in here (ft-deskkeys.cpp has those), so tests can drive it.
#pragma once

#include "autocorrect.h"
#include "handle.h"
#include "keyboard.h"
#include "touchpad.h"
#include "touchreader.h"

#include <optional>
#include <string>
#include <vector>

namespace desk {

struct Frame {
    int64_t ns = 0;      // the capture time
    Hand hands[2];       // left, right, in the room
    Vec3 head_back;      // the head's +z axis there
};

class Session {
public:
    Keyboard keys;
    TouchReader touch;
    Touchpad pad;
    AutoCorrect correct;   // does nothing without a word list
    bool pad_on = true, pad_right = true;

    struct Out {
        std::vector<Key> keys;
        Touchpad::Mouse mouse;
        int clicks = 0;                 // keys pressed, for the sound
        bool big = false;               // ...Space, Enter or Backspace
        std::optional<Board> placed;    // remember this one: placed anew, dragged, or its height corrected
        bool opened = false, closed = false, gave_up = false;
    };
    // DESKS: the keyboards placed in this room before. ALLOWED: it may be there now (settings, games, a real keyboard).
    Out step(const Frame &f, const std::vector<Board> &desks, bool allowed);
    void place(int64_t ns) { placing_until_ = ns + 30'000'000'000, flat_.reset(); }   // both hands flat: put it there
    bool placing() const { return placing_until_ != 0; }
    void cancel_placing() { placing_until_ = 0; }
    const char *missing() const { return flat_.missing(); }   // placing: what isn't right yet

    bool open() const { return open_; }
    bool at(int hand) const { return at_[hand]; }   // this hand is at the desk: no ray, no pinch
    bool on_pad() const { return on_pad_; }
    int dragging() const { return handle_.hand(); }
    bool caps() const { return caps_; }
    std::vector<int> lit(int64_t ns) const;   // picture.h's Look::lit

private:
    void open_at(const Board &b, int64_t ns, Out &out);
    void close(Out &out);
    void hands_on_desk(const Frame &f, Out &out);
    void use_pad(const Frame &f, Out &out);
    void type(const Frame &f, Out &out);
    void light(int code, int64_t ns);

    FlatHands flat_;
    Handle handle_;
    bool open_ = false, at_[2]{}, on_pad_ = false, caps_ = false;
    int64_t placing_until_ = 0, near_since_ = 0, away_since_ = 0;
    float saved_height_ = 0, touch_down_ = 0;
    int touch_frames_ = 0;
    struct Lit {
        int code;
        int64_t until;
    };
    std::vector<Lit> lit_;
};

}  // namespace desk
