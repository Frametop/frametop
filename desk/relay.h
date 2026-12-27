// The desk keyboard's wires: its keys and its mouse to the input relay, as a keyboard and a mouse lent over the network
// are (input/input-relay.py, "Host devices"), so shortcuts, layouts, remote displays and Steam work as with those; and
// which hands are on it to the pointer helper. All on one socket, @ft_deskkeys, which also takes the commands.
#pragma once

#include "keys.h"
#include "touchpad.h"

#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace desk {

int evdev_code(int vk);   // a Windows key code's KEY_*, 0: none

// Key events as evdev triples ("T C V T C V ..."), with what's down kept: a key goes down once and comes up once.
class DownKeys {
public:
    std::string events(const std::vector<Key> &keys);
    std::string release();   // everything up
    bool any() const { return !down_.empty(); }

private:
    void put(std::string &out, int code, bool down);
    std::set<int> down_;
};
std::string mouse_events(const Touchpad::Mouse &m);

class Relay {
public:
    ~Relay();
    bool open(std::string &err);   // false: another copy runs
    void type(const std::vector<Key> &keys) { send_events("keyboard", keys_.events(keys)); }
    void point(const Touchpad::Mouse &m) { send_events("mouse", mouse_events(m)); }
    // Every frame. OPEN: the keyboard shows, so its two devices are there; HANDS: which are at the desk.
    void step(int64_t ns, bool open, bool pad, const bool hands[2]);
    void close_devices();
    // The relay's word: a real keyboard is connected (false while the relay is silent).
    bool real_keyboard() const { return real_keyboard_; }
    void notice(double seconds, const std::string &title, const std::string &detail);
    struct Command {
        std::string text, from;   // FROM: the sender's address, for answer()
    };
    std::vector<Command> commands();   // from this user's programs; the relay's answers are taken in here
    void answer(const Command &c, const std::string &text);

private:
    void send_events(const char *kind, const std::string &events);
    void send(const char *to, const std::string &text);
    int fd_ = -1;
    DownKeys keys_;
    bool there_ = false, mouse_there_ = false, real_keyboard_ = false, hands_[2]{}, open_ = false;
    int64_t hello_ns_ = 0, hands_ns_ = 0;
};

}  // namespace desk
