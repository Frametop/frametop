// A hand controller's buttons, to the pointer helper too, which does what Frametop maps them to
// (pointer/helper/mappedbuttons.h): "handbtn <left|right>/<button> 1|0" on @ft_pointer_helper as each
// goes down or up, each one down said again every kRepeatS (the helper lets go of one it hasn't heard
// of for 3 s, as its release was lost), and every one up when the driver goes. The helper reads the
// Frame controllers' buttons with SteamVR input, which gives it nothing from the hand controllers while
// the headset is worn (2026-12-15: none of its action sets active), so a chord whose button Frametop
// maps did nothing. Buttons by the Frame's input profile's names (ButtonLabel), but the system button,
// which is SteamVR's. With no helper they go nowhere; the send never waits (as scrolllink.h's).
#pragma once

#include "../../../conf/ftsock.h"
#include "buttonmap.h"

#include <cstdio>
#include <unistd.h>

namespace fthand {

class ButtonLink {
public:
    static constexpr double kRepeatS = 1;

    ~ButtonLink() {
        const bool none[kBtnCount] = {};
        for (bool right : {false, true}) Update(right, false, none, 0);
        if (fd_ >= 0) close(fd_);
    }

    // Each SteamVR frame, for each hand at now (s): whether its controller is in SteamVR, and the buttons
    // it presses (HandState::pressed, by int(Btn)).
    void Update(bool right, bool connected, const bool *pressed, double now) {
        Changes(right, connected, pressed, now, [this](const char *msg, int n) {
            if (fd_ < 0) fd_ = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
            ft_sock_send(fd_, FT_SOCK_POINTER_HELPER, msg, size_t(n), MSG_DONTWAIT);
        });
    }

    // Update's messages, each to out(msg, length).
    template <class Out> void Changes(bool right, bool connected, const bool *pressed, double now, Out out) {
        const bool repeat = now - repeatAt_[right] >= kRepeatS;
        if (repeat) repeatAt_[right] = now;
        for (int i = 0; i < kBtnCount; ++i) {
            const Btn b = Btn(i);
            if (b == Btn::None || b == Btn::System) continue;
            const bool on = connected && pressed[i];
            if (on == sent_[right][i] && !(on && repeat)) continue;
            sent_[right][i] = on;
            char msg[64];
            out(msg, std::snprintf(msg, sizeof msg, "handbtn %s/%s %d", right ? "right" : "left", ButtonLabel(b), on ? 1 : 0));
        }
    }

private:
    int fd_ = -1;
    bool sent_[2][kBtnCount] = {};   // what each hand's last message said of each button
    double repeatAt_[2] = {};
};

}  // namespace fthand
