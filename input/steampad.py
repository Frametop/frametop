"""Tells Steam which game has the gamepads (the input relay runs it).

Steam Input owns every gamepad and gives it to the app gamescope has focused, which a game on a
Frametop panel never is (screens/steampad.h). Steam has a switch of its own for that:
steam://forceinputappid/<app id>. ft-screens says the game ("steampad <app id>|stream|0"), and a
thread here asks Steam's UI to run it (steam/steamui.py). What was asked last is kept in Steam's UI
itself (window.__ftPad), so a new relay sees what the last one left and a new Steam is asked again.

Letting go is two: Steam's own UI (769) first, since 0 alone leaves the game with the pads until
gamescope's focus next changes (2026-12-09).
"""

import os
import sys
import threading

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "steam"))
import steamui  # noqa: E402

LEASE = 5.0  # no word from ft-screens this long (it went): the pads are Steam's again
CHECK = 3.0  # Steam is asked this often while a game has the pads
STREAM = "stream"  # whatever Remote Play streams: the game Steam itself says runs


def parse(word):
    """"steampad"'s word as an app id, STREAM or 0; None for anything else."""
    if word == STREAM:
        return STREAM
    return int(word) if word.isascii() and word.isdigit() and int(word) <= 0xFFFFFFFF else None


def expression(app):
    """The app id that has the pads once run (0: none), in Steam's UI."""
    want = "(window.SteamUIStore && SteamUIStore.MainRunningAppID) || 0" if app == STREAM else str(app)
    return """(() => {
  const app = %s, go = id => SteamClient.URL.ExecuteSteamURL('steam://forceinputappid/' + id);
  if ((window.__ftPad || 0) !== app) {
    if (app) go(app); else { go(769); go(0); }
    window.__ftPad = app;
  }
  return app;
})()""" % want


class SteamPad:
    """evaluate(expression): in Steam's UI (steamui.SteamUnreachable when it can't)."""

    def __init__(self, log, evaluate=steamui.evaluate):
        self.log, self.evaluate = log, evaluate
        self.want, self.until = 0, 0.0
        self.done = None  # what Steam said last (None: not asked yet, so it's asked to let go at the start)
        self.wake = threading.Event()

    def start(self):
        threading.Thread(target=self.run, name="steampad", daemon=True).start()

    def word(self, app, now):
        """ft-screens' word."""
        self.until = now + LEASE
        self.set(app)

    def tick(self, now):
        if self.want and now >= self.until:
            self.set(0)

    def set(self, app):
        if app != self.want:
            self.want = app
            self.wake.set()

    def run(self):
        while True:
            self.step()
            # Nothing to ask again once Steam has let go.
            self.wake.wait(CHECK if self.want or self.done is None else None)
            self.wake.clear()

    def step(self):
        want = self.want
        try:
            got = self.evaluate(expression(want))
        except steamui.SteamUnreachable as e:
            if self.done is not None:
                self.log(f"gamepads: can't ask Steam ({e})")
            self.done = None
            return
        if got != self.done and (got or self.done):
            self.log(f"gamepads: Steam game {got} has them" if got else "gamepads: Steam's own again")
        self.done = got
