"""Whose Super's shortcuts are while an app that keeps its own is typed in (the input relay runs it;
docs/floating-windows.md, "Apps with their own shortcuts").

ft-floatd says such an app's window has the keyboard ("appkeys 1 SESSION NAME", float/ft_appkeys.py).
They're the app's then, until Super is tapped twice on its own: Frametop has them from there, until
the next double tap, or until typing goes to another window or panel and comes back. The taps are
counted here, before anything reaches the app, so one that hangs can't keep them.

Nothing waits for a double tap but a single tap's own binding (the Steam menu), and only while
Frametop has the shortcuts in such an app: Super with another key goes at once, as ever.
"""

LAPSE = 5.0  # ft-floatd renews its "appkeys 1" every second; the shortcuts are Frametop's again this long after
DOUBLE_TAP = 0.4  # s from one bare tap's release to the next one's, at most
RENEW = 1.0  # ft-floatd hears that often that they're the app's (it lets go by itself: ft_appmouse.LAPSE)
NOTICE_SECONDS = 5
NAME_MAX = 24  # characters of the app's name in the pill, so the way out still fits (noticeart.h's kMaxTitle)


def pill(name, escaped, entered):
    """The pill's words: who has the keys, and how to change that. entered: the window just got the
    keyboard (after a double tap back to the app the way out is known)."""
    if escaped:
        return f"Keys: Frametop · 2× Super for {name}"
    return f"Keys: {name}" + (" · 2× Super for Frametop" if entered else "")


class AppShortcuts:
    """notice(seconds, text) shows a pill; tell(owned) tells ft-floatd whether the shortcuts are the app's."""

    def __init__(self, log, notice, tell):
        self.log, self.notice, self.tell = log, notice, tell
        self.until = 0.0  # such an app's window has the desktop's keyboard until then (LAPSE)
        self.session = None  # ft-floatd's number for this time it has it: another one is another window, or a return
        self.name = "the app"
        self.typed = False  # it's typed in (update)
        self.escaped = False  # ...and Frametop has the shortcuts for now
        self.tap_until = 0.0  # another bare tap of Super until then makes it two
        self.later = None  # a single tap's action, done once no second tap came
        self.told, self.told_at = False, 0.0

    def said(self, on, session, name, now):
        """ft-floatd's word. An older one gives neither session nor name."""
        self.until = now + LAPSE if on else 0.0
        if on and session != self.session:
            self.typed = self.escaped = False  # (a lost "appkeys 0" in between changes nothing)
            self.session = session
        if on and name:
            self.name = name.replace("|", " ")[:NAME_MAX].strip()

    def update(self, now, typed):
        """Each turn of the loop. typed: the app's window is what's typed in now."""
        if self.later and now >= self.tap_until:
            self.interrupted()
        if typed and not self.typed:
            self.escaped = False
            self.notice(NOTICE_SECONDS, pill(self.name, False, True))
        self.typed = typed
        self.say(now)

    def say(self, now):
        owned = self.typed and not self.escaped
        if owned != self.told or (owned and now >= self.told_at + RENEW):
            self.told, self.told_at = owned, now
            self.tell(owned)

    def tap(self, now):
        """Super was tapped on its own in the app's window. True for the second of two: they changed hands."""
        if now >= self.tap_until:
            self.interrupted()  # (one before it that was over, and not done yet)
            self.tap_until = now + DOUBLE_TAP
            return False
        self.tap_until, self.later = 0.0, None
        self.escaped = not self.escaped
        self.log(f"Super tapped twice: its shortcuts are {'Frametop' if self.escaped else self.name}'s")
        self.notice(NOTICE_SECONDS, pill(self.name, self.escaped, False))
        self.say(now)
        return True

    def interrupted(self):
        """Anything else was pressed, clicked or scrolled, or the wait is over: the last tap was a single one."""
        self.tap_until = 0.0
        later, self.later = self.later, None
        if later:
            later()

    def timeout(self, now, default):
        """The loop's longest wait: a single tap's action comes on time."""
        return max(0.0, min(default, self.tap_until - now)) if self.later else default
