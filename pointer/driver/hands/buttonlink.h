// A hand controller's chord buttons, to the pointer helper too, which does what Frametop maps them to
// (pointer/helper/mappedbuttons.h; the messages: conf/handbuttons.h). The helper reads the Frame
// controllers' buttons with SteamVR input, which gives it nothing from the hand controllers while the
// headset is worn (2026-12-15: none of its action sets active), so a chord whose button Frametop maps did
// nothing. Every button but the system button, which is SteamVR's, and every one up when the driver goes.
// With no helper they go nowhere; the send never waits (as scrolllink.h's).
//
// The buttons the helper takes for Frametop alone (its "taken" file) are kept from SteamVR: ForSteamVR.
#pragma once

#include "../../../conf/ftsock.h"
#include "../../../conf/handbuttons.h"
#include "buttonmap.h"

#include <string>
#include <unistd.h>

namespace fthand {

class ButtonLink {
public:
    ~ButtonLink() {
        const bool none[kBtnCount] = {};
        for (bool right : {false, true}) Update(right, false, none, 0);
        if (fd_ >= 0) close(fd_);
    }

    // Each SteamVR frame, for each hand at now (s): whether its controller is in SteamVR, and the buttons
    // its chords press (by int(Btn)).
    void Update(bool right, bool connected, const bool *pressed, double now) {
        Changes(right, connected, pressed, now, [this](const char *msg, int n) {
            if (fd_ < 0) fd_ = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
            ft_sock_send(fd_, FT_SOCK_POINTER_HELPER, msg, size_t(n), MSG_DONTWAIT);
        });
    }

    // Update's messages, each to out(msg, length).
    template <class Out> void Changes(bool right, bool connected, const bool *pressed, double now, Out out) {
        const bool repeat = now - repeatAt_[right] >= ftbuttons::kRepeatS;
        if (repeat) repeatAt_[right] = now;
        for (int i = 0; i < kBtnCount; ++i) {
            const Btn b = Btn(i);
            if (b == Btn::None || b == Btn::System) continue;
            const bool on = connected && pressed[i];
            if (on == sent_[right][i] && !(on && repeat)) continue;
            sent_[right][i] = on;
            char msg[64];
            out(msg, ftbuttons::Press(msg, sizeof msg, right, ButtonLabel(b), on));
        }
    }

    // The "taken" file's text and how long ago it was written (s; negative: there is none).
    void Taken(const std::string &text, double age) {
        for (bool right : {false, true})
            for (int i = 0; i < kBtnCount; ++i) taken_[right][i] = ftbuttons::Takes(text, age, right, ButtonLabel(Btn(i)));
    }
    // Whether a chord's press of a button goes to SteamVR too.
    bool ForSteamVR(bool right, Btn b) const { return !taken_[right][int(b)]; }

private:
    int fd_ = -1;
    bool sent_[2][kBtnCount] = {};    // what each hand's last message said of each button
    bool taken_[2][kBtnCount] = {};   // Frametop's alone now
    double repeatAt_[2] = {};
};

}  // namespace fthand
