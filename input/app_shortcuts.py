"""Whose the keyboard shortcuts are, for the input relay (docs/floating-windows.md, "Apps with their own
shortcuts"; conf/ft_shortcut_focus.py has the list).

They follow the typing: a window on the list that's typed in has them, and a click anywhere outside it
(another window, the wallpaper, empty space) gives them back to Frametop. Two kinds of window can be on it:

- A window on the desktop. ft-floatd says one of these has KWin's focus ("appkeys 1 SESSION NAME",
  float/ft_appkeys.py): AppShortcuts.
- A remote display, or an app panel. ft-screens says which has the typing, at the end of its "keyboard"
  message: Remote.
"""
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "conf"))
import ft_shortcut_focus as focus  # noqa: E402

LAPSE = 5.0  # ft-floatd renews its "appkeys 1" every second; the shortcuts are Frametop's again this long after
RENEW = 1.0  # ft-floatd hears that often that they're the app's (it lets go by itself: ft_appmouse.LAPSE)
SETTLE = 0.3  # the notice waits until they've been one window's this long: a click can pass through another
NOTICE = 1.5  # seconds it shows


class AppShortcuts:
    """tell(owned) tells ft-floatd whether the shortcuts are the focused app's."""

    def __init__(self, tell):
        self.tell = tell
        self.until = 0.0  # such an app's window has KWin focus until then (LAPSE)
        self.name = ""    # ...and the app's name
        self.told, self.told_at = False, 0.0

    def said(self, on, now, name=""):
        """ft-floatd's word."""
        self.until = now + LAPSE if on else 0.0
        self.name = name

    def update(self, now, owned):
        """Each turn of the loop. owned: such an app's window is actively focused and typed in now."""
        if owned != self.told or (owned and now >= self.told_at + RENEW):
            self.told, self.told_at = owned, now
            self.tell(owned)


class Remote:
    """The remote display or app panel that's typed in, by ft-screens' words for it: "computer CLIENT
    ADDRESS", or "app APP 0|1 LABEL" (1: it asks for the shortcuts). None: nothing remote has the typing, or an older
    ft-screens. layout() is the layout as it is now."""

    def __init__(self, layout):
        self.layout = layout
        self.words = []
        self.gets, self.name = True, ""  # whether it's on the list, and its name

    def said(self, words, rules):
        """ft-screens' words, each second and as they change."""
        self.words = words
        self.refresh(rules)

    def refresh(self, rules):
        """The rules changed."""
        self.gets, self.name = self.state(self.words, rules)

    def state(self, words, rules):
        """(whether a panel gets the shortcuts, its name)."""
        if words[:1] == ["app"] and len(words) > 2:
            return focus.app_gets(rules, words[1], words[2] == "1"), " ".join(words[3:]) or words[1]
        if words[:1] == ["computer"] and len(words) > 1:
            name = focus.computer_of(self.layout(), *words[1:3])
            return focus.computer_gets(rules, name), name
        return True, ""

    def entry(self, words):
        """Which entry of the list a panel is: (table, key), or None."""
        if words[:1] == ["app"] and len(words) > 1:
            return focus.APPS, words[1]
        if words[:1] == ["computer"] and len(words) > 1:
            return focus.COMPUTERS, focus.computer_of(self.layout(), *words[1:3])
        return None


class Notice:
    """The pill that says whose the shortcuts are, when they change hands. say(name) shows it."""

    def __init__(self, say):
        self.say = say
        self.said = self.seen = ""  # the window that has them, "" Frametop: as last shown, as last heard
        self.since = 0.0

    def update(self, now, name, quiet=False):
        """Each turn of the loop. quiet: nothing shows now (paused, or a VR game), and it isn't owed later."""
        if name != self.seen:
            self.seen, self.since = name, now
        if quiet:
            self.said = self.seen
        elif self.seen != self.said and now >= self.since + SETTLE:
            self.said = self.seen
            self.say(self.said.replace("|", "/") or "Frametop")  # (a "|" starts the pill's second line)

    def timeout(self, now, limit):
        """How long the loop may sleep: until a notice is due."""
        return limit if self.seen == self.said else min(limit, max(0.0, self.since + SETTLE - now))
