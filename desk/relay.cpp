#include "relay.h"

#include "layout.h"

#include "../conf/ftsock.h"

#include <linux/input-event-codes.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>

namespace desk {

namespace {
constexpr const char *kDevice = "desk";   // our host id at the relay
constexpr int64_t kSecond = 1'000'000'000;

void triple(std::string &out, int type, int code, int value) {
    if (!out.empty()) out += ' ';
    out += std::to_string(type) + ' ' + std::to_string(code) + ' ' + std::to_string(value);
}
void sync(std::string &out) { triple(out, EV_SYN, SYN_REPORT, 0); }
}  // namespace

int evdev_code(int vk) {
    static constexpr int kLetters[26] = {KEY_A, KEY_B, KEY_C, KEY_D, KEY_E, KEY_F, KEY_G, KEY_H, KEY_I, KEY_J, KEY_K, KEY_L, KEY_M,
                                         KEY_N, KEY_O, KEY_P, KEY_Q, KEY_R, KEY_S, KEY_T, KEY_U, KEY_V, KEY_W, KEY_X, KEY_Y, KEY_Z};
    if (vk >= 'A' && vk <= 'Z') return kLetters[vk - 'A'];
    if (vk == '0') return KEY_0;
    if (vk >= '1' && vk <= '9') return KEY_1 + vk - '1';
    switch (vk) {
        case kBackspace: return KEY_BACKSPACE;
        case kTab: return KEY_TAB;
        case kEnter: return KEY_ENTER;
        case kShift: return KEY_LEFTSHIFT;
        case kCtrl: return KEY_LEFTCTRL;
        case kAlt: return KEY_LEFTALT;
        case kSuper: return KEY_LEFTMETA;
        case kCaps: return KEY_CAPSLOCK;
        case kEsc: return KEY_ESC;
        case kSpace: return KEY_SPACE;
        case kLeft: return KEY_LEFT;
        case kUp: return KEY_UP;
        case kRight: return KEY_RIGHT;
        case kDown: return KEY_DOWN;
        case 186: return KEY_SEMICOLON;
        case 187: return KEY_EQUAL;
        case 188: return KEY_COMMA;
        case 189: return KEY_MINUS;
        case 190: return KEY_DOT;
        case 191: return KEY_SLASH;
        case 192: return KEY_GRAVE;
        case 219: return KEY_LEFTBRACE;
        case 220: return KEY_BACKSLASH;
        case 221: return KEY_RIGHTBRACE;
        case kQuote: return KEY_APOSTROPHE;
        default: return 0;
    }
}

void DownKeys::put(std::string &out, int code, bool down) {
    if (!code || down == (down_.count(code) > 0)) return;
    if (down) down_.insert(code);
    else down_.erase(code);
    triple(out, EV_KEY, code, down);
    sync(out);
}

std::string DownKeys::events(const std::vector<Key> &keys) {
    std::string out;
    for (const Key &k : keys) {
        const int code = evdev_code(k.vk);
        if (k.kind == Key::Tap) put(out, code, false);   // held already: it types again
        if (k.kind != Key::Up) put(out, code, true);
        if (k.kind != Key::Down) put(out, code, false);
    }
    return out;
}

std::string DownKeys::release() {
    std::string out;
    for (const int code : std::set<int>(down_)) put(out, code, false);
    return out;
}

std::string mouse_events(const Touchpad::Mouse &m) {
    std::string out;
    if (m.dx || m.dy) {
        if (m.dx) triple(out, EV_REL, REL_X, m.dx);
        if (m.dy) triple(out, EV_REL, REL_Y, m.dy);
        sync(out);
    }
    auto press = [&](int button, bool down) { triple(out, EV_KEY, button, down), sync(out); };
    for (const char c : m.left) press(BTN_LEFT, c == 'd');
    for (int i = 0; i < m.right_clicks; ++i) press(BTN_RIGHT, true), press(BTN_RIGHT, false);
    for (int i = 0; i < m.middle_clicks; ++i) press(BTN_MIDDLE, true), press(BTN_MIDDLE, false);
    if (m.wheel) triple(out, EV_REL, REL_WHEEL_HI_RES, m.wheel), sync(out);
    return out;
}

Relay::~Relay() {
    close_devices();
    if (fd_ >= 0) close(fd_);
}

bool Relay::open(std::string &err) {
    fd_ = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    const int on = 1;
    sockaddr_un addr;
    const socklen_t len = ft_sock_addr(FT_SOCK_DESKKEYS, &addr);
    if (fd_ < 0 || setsockopt(fd_, SOL_SOCKET, SO_PASSCRED, &on, sizeof on) != 0 ||
        bind(fd_, reinterpret_cast<const sockaddr *>(&addr), len) != 0)
        return err = std::string("@" FT_SOCK_DESKKEYS ": ") + std::strerror(errno), false;
    return true;
}

void Relay::send(const char *to, const std::string &text) { ft_sock_send(fd_, to, text.data(), text.size(), MSG_DONTWAIT); }

void Relay::send_events(const char *kind, const std::string &events) {
    if (!events.empty()) send(FT_SOCK_RELAY, std::string("hostev ") + kDevice + " " + kind + " " + events);
}

void Relay::close_devices() {
    send_events("keyboard", keys_.release());
    if (there_) send(FT_SOCK_RELAY, std::string("hostbye ") + kDevice + " keyboard");
    if (mouse_there_) send(FT_SOCK_RELAY, std::string("hostbye ") + kDevice + " mouse");
    there_ = mouse_there_ = false;
}

void Relay::step(int64_t ns, bool open, bool pad, const bool hands[2]) {
    if (open != open_ || ns - hello_ns_ > kSecond) {
        if (!open && open_) close_devices();
        send(FT_SOCK_RELAY, std::string("deskhello ") + (open ? "1" : "0"));
        if (open) {
            send(FT_SOCK_RELAY, std::string("hostdev ") + kDevice + " keyboard Desk");
            if (pad) send(FT_SOCK_RELAY, std::string("hostdev ") + kDevice + " mouse Desk Touchpad");
            there_ = true, mouse_there_ = pad;
        }
        open_ = open, hello_ns_ = ns;
    }
    if (hands[0] != hands_[0] || hands[1] != hands_[1] || ((hands[0] || hands[1]) && ns - hands_ns_ > kSecond / 4)) {
        hands_[0] = hands[0], hands_[1] = hands[1], hands_ns_ = ns;
        send(FT_SOCK_POINTER_HELPER, std::string("deskhands ") + (hands[0] ? "1 " : "0 ") + (hands[1] ? "1" : "0"));
    }
}

void Relay::notice(double seconds, const std::string &title, const std::string &detail) {
    send(FT_SOCK_SCREENS, seconds > 0 ? "notice " + std::to_string(seconds) + " " + title + "|" + detail : "notice off");
}

std::vector<Relay::Command> Relay::commands() {
    std::vector<Command> got;
    for (int i = 0; i < 16; ++i) {
        char buf[512];
        alignas(cmsghdr) char ctl[CMSG_SPACE(sizeof(ucred))];
        sockaddr_un from{};
        iovec io{buf, sizeof buf};
        msghdr msg{};
        msg.msg_name = &from, msg.msg_namelen = sizeof from, msg.msg_iov = &io, msg.msg_iovlen = 1;
        msg.msg_control = ctl, msg.msg_controllen = sizeof ctl;
        const ssize_t n = recvmsg(fd_, &msg, MSG_DONTWAIT);
        if (n < 0) break;
        const cmsghdr *c = CMSG_FIRSTHDR(&msg);
        ucred who{};
        if (c && c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_CREDENTIALS) std::memcpy(&who, CMSG_DATA(c), sizeof who);
        if (!c || who.uid != getuid()) continue;
        const std::string text(buf, static_cast<size_t>(n));
        if (text.rfind("deskrelay ", 0) == 0) real_keyboard_ = text == "deskrelay 1";
        else got.push_back({text, std::string(reinterpret_cast<const char *>(&from), msg.msg_namelen)});
    }
    return got;
}

void Relay::answer(const Command &c, const std::string &text) {
    if (c.from.size() <= sizeof(sa_family_t)) return;   // an unbound sender: nowhere to answer
    sendto(fd_, text.data(), text.size(), MSG_DONTWAIT | MSG_NOSIGNAL, reinterpret_cast<const sockaddr *>(c.from.data()),
           static_cast<socklen_t>(c.from.size()));
}

}  // namespace desk
