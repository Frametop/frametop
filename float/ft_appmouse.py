"""Super with the mouse, while an app that keeps its own Super shortcuts has them (docs/floating-windows.md, "Apps
with their own shortcuts"): Super+click, Super+drag and Super+wheel over its window are the app's.

Two things take them first, and ft-floatd has both leave them: ft-screens over a floating window's panel (window
drag and Super+wheel's scale: "appkeys PANEL", every second, 0 when it ends), and KWin's own Super+button bindings,
which it acts on even while the app holds its shortcuts back (session/window-drag.sh). The input relay says whose
Super is ("appkeys 1", every second, and "appkeys 0": input/app_shortcuts.py), and ft-floatd forgets it when the
relay stops saying so.
"""
import os
import time

LAPSE = 3.0  # the relay renews its "appkeys 1" every second
WINDOW_DRAG = os.path.join(os.path.dirname(os.path.dirname(os.path.realpath(__file__))), "session", "window-drag.sh")
# There while KWin's bindings are off, so an ft-floatd that starts after one that died puts them back.
MARK = os.path.join(os.environ.get("XDG_RUNTIME_DIR") or "/tmp", "frametop-window-drag-off")


class KWinDrag:
    """KWin's Super+button bindings, off and back. run(argv, done) starts a program and calls done() once it
    ends. One runs at a time: the last one asked for has to be the one that stays."""

    def __init__(self, run, mark=MARK):
        self.run, self.mark = run, mark
        self.off = os.path.exists(mark)  # as KWin has them
        self.want = self.running = False

    def set(self, off):
        self.want = off
        self.go()

    def go(self):
        """What was asked for, unless it's so already. Once at the start too: that puts back what a dead one left."""
        if self.running or self.want == self.off:
            return
        self.running, off = True, self.want
        if off:
            with open(self.mark, "w", encoding="utf-8"):
                pass

        def done():
            self.running, self.off = False, off
            if not off:
                try:
                    os.unlink(self.mark)
                except FileNotFoundError:
                    pass
            self.go()
        # (without words it reads the user's setting again)
        self.run([WINDOW_DRAG, "--live", *(["off", "none", "none", "none"] if off else [])], done)


class AppMouse:
    """panel() is the floating panel of the window with the keyboard, 0 for one on a screen; tell(text) tells
    ft-screens; drag_mod() is WINDOW_DRAG_MOD; every(seconds, fn) calls fn until it returns False."""

    def __init__(self, panel, tell, drag_mod, kwin, every, clock=time.monotonic):
        self.panel, self.tell, self.drag_mod, self.kwin, self.every, self.clock = panel, tell, drag_mod, kwin, every, clock
        self.until = 0.0
        self.on = self.renewing = False

    def said(self, on):
        """The input relay's word: Super is the app's (1), or Frametop's again."""
        self.until = self.clock() + LAPSE if on else 0.0
        if on and not self.on:
            self.on = True
            self.kwin.set(self.drag_mod() in ("meta", "super"))  # (Alt's or none: KWin leaves Super+click alone)
            self.tell(f"appkeys {self.panel()}")
            if not self.renewing:
                self.renewing = True
                self.every(1, self.renew)
        elif self.on and not on:
            self.end()

    def end(self):
        self.on = False
        self.kwin.set(False)
        self.tell("appkeys 0")

    def renew(self):
        self.renewing = self.on and self.clock() < self.until
        if self.renewing:
            self.tell(f"appkeys {self.panel()}")
        elif self.on:
            self.end()
        return self.renewing
