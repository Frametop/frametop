"""What KWin and ft-screens leave alone while the focused app has the keyboard shortcuts (docs/floating-windows.md,
"Apps with their own shortcuts"; ft_appkeys.py): Super+click, Super+drag and Super+wheel over its window, and Plasma's
own key combinations (Alt+Tab, Meta+E), are the app's.

Three things take them first, and ft-floatd has each leave them: ft-screens over a floating window's panel (window
drag and Super+wheel's scale: "appkeys PANEL", every second, 0 when it ends), KWin's own Super+button bindings,
which it acts on even while the app holds its shortcuts back (session/window-drag.sh), and its global shortcuts. The
input relay says whose they are ("appkeys 1", every second, and "appkeys 0": input/app_shortcuts.py), and ft-floatd
forgets it when the relay stops saying so.
"""
import os
import time

LAPSE = 3.0  # the relay renews its "appkeys 1" every second
WINDOW_DRAG = os.path.join(os.path.dirname(os.path.dirname(os.path.realpath(__file__))), "session", "window-drag.sh")
# There while KWin's bindings are off, so an ft-floatd that starts after one that died puts them back.
MARK = os.path.join(os.environ.get("XDG_RUNTIME_DIR") or "/tmp", "frametop-window-drag-off")

BLOCK_MARK = os.path.join(os.environ.get("XDG_RUNTIME_DIR") or "/tmp", "frametop-shortcuts-blocked")  # (as MARK)


class KWinShortcuts:
    """Plasma's global shortcuts, blocked and back: block(on) tells KGlobalAccel (its blockGlobalShortcuts, which
    leaves the user's settings as they are)."""

    def __init__(self, block, mark=BLOCK_MARK):
        self.block, self.mark = block, mark
        self.off = os.path.exists(mark)  # as KGlobalAccel has them

    def go(self):
        """At the start: puts back what a dead one left blocked."""
        self.set(False)

    def set(self, off):
        if off == self.off:
            return
        self.off = off
        if off:
            with open(self.mark, "w", encoding="utf-8"):
                pass
        self.block(off)
        if not off:
            try:
                os.unlink(self.mark)
            except FileNotFoundError:
                pass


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
    ft-screens; drag_mod() is WINDOW_DRAG_MOD; kwin a KWinDrag, shortcuts a KWinShortcuts; every(seconds, fn) calls fn until it returns False."""

    def __init__(self, panel, tell, drag_mod, kwin, shortcuts, every, clock=time.monotonic):
        self.panel, self.tell, self.drag_mod, self.kwin = panel, tell, drag_mod, kwin
        self.shortcuts, self.every, self.clock = shortcuts, every, clock
        self.until = 0.0
        self.on = self.renewing = False

    def said(self, on):
        """The input relay's word: the shortcuts are the app's (1), or Frametop's again."""
        self.until = self.clock() + LAPSE if on else 0.0
        if on and not self.on:
            self.on = True
            self.kwin.set(self.drag_mod() in ("meta", "super"))  # (Alt's or none: KWin leaves Super+click alone)
            self.shortcuts.set(True)
            self.tell(f"appkeys {self.panel()}")
            if not self.renewing:
                self.renewing = True
                self.every(1, self.renew)
        elif self.on and not on:
            self.end()

    def end(self):
        self.on = False
        self.kwin.set(False)
        self.shortcuts.set(False)
        self.tell("appkeys 0")

    def renew(self):
        self.renewing = self.on and self.clock() < self.until
        if self.renewing:
            self.tell(f"appkeys {self.panel()}")
        elif self.on:
            self.end()
        return self.renewing
