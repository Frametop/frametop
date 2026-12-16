// A hand controller's chord buttons, to the pointer helper too, which does what Frametop maps them to
// (pointer/helper/mappedbuttons.h; the messages: conf/handbuttons.h). The helper reads the Frame
// controllers' buttons with SteamVR input, which gives it nothing from the hand controllers while the
// headset is worn (2026-12-15: none of its action sets active), so a chord whose button Frametop maps did
// nothing. Every button but the system button, which is SteamVR's, and every one up when the driver goes.
// With no helper they go nowhere; the send never waits (as scrolllink.h's), so one that finds the helper's
// queue full is tried again each frame.
//
// The buttons the helper takes for Frametop alone (its "taken" file) are kept from SteamVR: ForSteamVR.
#pragma once

#include "../../../conf/ftsock.h"
#include "../../../conf/handbuttons.h"
#include "buttonmap.h"

#include <cerrno>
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

    // Whether a button is down that wasn't (as Update's arguments): Taken should be up to date before that Update.
    bool Begins(bool right, bool connected, const bool *pressed) const {
        for (int i = 0; i < kBtnCount; ++i)
            if (Sent(Btn(i)) && connected && pressed[i] && !down_[right][i]) return true;
        return false;
    }

    // Each SteamVR frame, for each hand at now (s): whether its controller is in SteamVR, and the buttons
    // its chords press (by int(Btn)).
    void Update(bool right, bool connected, const bool *pressed, double now) {
        Changes(right, connected, pressed, now, [this](const char *msg, int n) {
            if (fd_ < 0) fd_ = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
            const int err = ft_sock_send(fd_, FT_SOCK_POINTER_HELPER, msg, size_t(n), MSG_DONTWAIT);
            return err != EAGAIN && err != ENOBUFS;
        });
    }

    // Update's messages, each to out(msg, length): false if it must be said again.
    template <class Out> void Changes(bool right, bool connected, const bool *pressed, double now, Out out) {
        const bool repeat = now - repeatAt_[right] >= ftbuttons::kRepeatS;
        if (repeat) repeatAt_[right] = now;
        for (int i = 0; i < kBtnCount; ++i) {
            const Btn b = Btn(i);
            if (!Sent(b)) continue;
            const bool on = connected && pressed[i];
            bool &down = down_[right][i], &told = told_[right][i], &again = again_[right][i];
            if (on != down) {
                down = on, since_[right][i] = now, kept_[right][i] = on && taken_[right][i];
                again = on && told;   // (pressed again before its release was in: that goes first)
            }
            const auto say = [&](ftbuttons::Say what) {
                char msg[64];
                return out(msg, ftbuttons::Press(msg, sizeof msg, right, ButtonLabel(b), what, since_[right][i]));
            };
            if (told && (!on || again)) {
                if (!say(ftbuttons::Say::Up)) continue;
                told = again = false;
            }
            if (on && !told) told = say(ftbuttons::Say::Down);
            else if (on && repeat) say(ftbuttons::Say::Still);
        }
    }

    // The "taken" file's text and how long ago it was written (s; negative: there is none).
    void Taken(const std::string &text, double age) {
        const std::string now = age >= 0 && age < ftbuttons::kLetGoS ? text : "";
        if (now == takenText_) return;
        takenText_ = now;
        for (bool right : {false, true})
            for (int i = 0; i < kBtnCount; ++i) taken_[right][i] = ftbuttons::Takes(text, age, right, ButtonLabel(Btn(i)));
    }
    // Whether a chord's press of a button goes to SteamVR too: as it was when the press began, so a fist
    // held while a game starts or ends is no press out of nowhere there.
    bool ForSteamVR(bool right, Btn b) const { return !(down_[right][int(b)] ? kept_ : taken_)[right][int(b)]; }

private:
    static bool Sent(Btn b) { return b != Btn::None && b != Btn::System; }   // (the system button is SteamVR's)

    int fd_ = -1;
    bool down_[2][kBtnCount] = {};    // each hand's buttons
    double since_[2][kBtnCount] = {}; // ...since when
    bool told_[2][kBtnCount] = {};    // ...as the helper has been told
    bool again_[2][kBtnCount] = {};   // ...pressed again since a release it hasn't been told of
    bool kept_[2][kBtnCount] = {};    // ...down, and Frametop's alone when the press began
    bool taken_[2][kBtnCount] = {};   // Frametop's alone now
    std::string takenText_;           // the file's text taken_ is from ("": none, or old)
    double repeatAt_[2] = {};
};

}  // namespace fthand
