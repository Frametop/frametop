// Hide Screens lasts through a VR game (hidekeep.h, issue 151): the switch as games start and end, a
// flapping PC game over Steam Link, and a gaze calibration's own hide.
#include "../hidekeep.h"

#include <cstdio>

namespace {

// ft-screens' side of it in the always mode, with "During VR games" at hide (the default) or visible.
struct Screens {
    bool visibleInGames = false, game = false, manual = false;
    hidekeep::Keep keep;

    bool Always() const { return !game || visibleInGames; }   // EffectiveMode() is the always mode
    bool Shown() const { return Always() ? !manual : manual; }   // (the dashboard closed)
    void Say(bool want, bool brief = false) {
        const bool shown = Shown();
        manual = Always() ? !want : want;
        keep.Said(brief, shown);
    }
    void Game(bool on) {
        const bool was = Always();
        game = on;
        manual = keep.Flip(was, Always(), manual);
    }
};

}  // namespace

int main() {
    int failed = 0;
    auto check = [&](const char *what, bool ok) {
        std::printf("%s %s\n", ok ? "ok" : "FAIL", what);
        failed += !ok;
    };
    {
        Screens s;
        s.Game(true);
        check("a game hides the screens", !s.Shown());
        s.Game(false);
        check("...and its end brings them back", s.Shown());
        s.Say(false);
        bool shown = false;
        for (int i = 0; i < 20; ++i) s.Game(i % 2 == 0), shown = shown || s.Shown();
        check("hidden by you: a game that comes and goes never shows them (issue 151)", !shown && !s.game);
        s.Say(true);
        check("...until you do", s.Shown());
        s.Game(true), s.Game(false);
        check("...and then they're back after a game again", s.Shown());
    }
    {
        Screens s;
        s.Say(false), s.Game(true), s.Say(true);
        check("shown over the game: shown", s.Shown());
        s.Game(false);
        check("...and after it, though hidden before it", s.Shown());
    }
    {
        Screens s;
        s.Game(true), s.Say(true), s.Say(false), s.Game(false);
        check("a look at them during a game: back after it", s.Shown());
        s.Say(false), s.Game(true), s.Say(true), s.Say(false), s.Game(false);
        check("...or still hidden, if they were before it", !s.Shown());
    }
    {
        Screens s;
        s.visibleInGames = true;
        s.Say(false), s.Game(true);
        check("up in games, hidden by you: a game's start doesn't show them", !s.Shown());
        s.Game(false);
        check("...nor its end", !s.Shown());
    }
    {
        Screens s;
        s.Say(false, true), s.Game(true), s.Game(false);
        check("a calibration's hide isn't yours: a game lets go of it", s.Shown());
        s.Say(false), s.Say(false, true), s.Game(true), s.Game(false);
        check("...yours under it stays", !s.Shown());
    }
    {
        Screens s;
        s.Say(false), s.Game(true), s.Say(true), s.Say(false, true), s.Game(false);
        check("shown over a game, then a calibration in it: shown after both", s.Shown());
    }
    {
        // the modes whose switch shows the screens: a game's start and end turn it off, as ever
        hidekeep::Keep k;
        check("the other modes: a show doesn't last", !k.Flip(false, false, true) && !k.Flip(false, false, false));
    }
    std::printf(failed ? "%d failed\n" : "all passed\n", failed);
    return failed != 0;
}
