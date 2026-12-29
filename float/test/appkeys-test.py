#!/usr/bin/env python3
"""ft-floatd's word to the input relay for apps that get the keyboard shortcuts (ft_appkeys.py),
offline: what it says as windows come and go, against a socket of the test's own.

  float/test/appkeys-test.py
"""
import os
import socket
import sys

HERE = os.path.dirname(os.path.realpath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
import ft_appkeys  # noqa: E402

failed = 0


def check(what, got, want):
    global failed
    ok = got == want
    failed += not ok
    print(f"{'ok  ' if ok else 'FAIL'}  {what}" + ("" if ok else f": got {got!r}, want {want!r}"))


class Info:
    """A desktop file, as far as the shortcuts go."""

    def __init__(self, value, name="", app=""):
        self.value, self.name, self.app = value, name, app

    def get_id(self):
        return self.app + ".desktop"

    def get_name(self):
        return self.name

    def get_string(self, key):
        return self.value if key == "X-Frametop-Shortcuts" else None


relay = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
address = f"\0ft_appkeys_test_{os.getpid()}"
relay.bind(address)
relay.setblocking(False)


def said():
    out = []
    while True:
        try:
            out.append(relay.recv(100).decode())
        except BlockingIOError:
            return out


entries = {"helioglass": Info("app", "Helio Glass", "helioglass"), "org.kde.konsole": Info(None, "Konsole", "org.kde.konsole"),
           "odd": Info("frametop", "Odd", "odd"), "brave-browser": Info(None, "Brave", "com.brave.Browser")}
timers = []
rules = {}
keys = ft_appkeys.AppKeys(lambda app, cls: entries.get(app), lambda: rules, lambda s, fn: timers.append(fn), lambda *a: None, address)


def switch(**apps):
    """The user's switches, and the word that they changed."""
    rules.clear()
    rules.update({"shortcut_focus": {"apps": apps}} if apps else {})
    keys.changed()


def second():
    """A second goes by: the timers that want to go on do."""
    timers[:] = [fn for fn in timers if fn()]


def window(wid, app):
    return {"id": wid, "app": app, "cls": app}


keys.activated(window("a", "org.kde.konsole"))
second()
check("an app that says nothing: nothing said", said(), [])
keys.activated(window("b", "helioglass"))
second()
second()
check("an app that keeps its shortcuts: said at once and again each second", said(), ["appkeys 1 1 Helio Glass"] * 3)
keys.activated(window("c", "helioglass"))
second()
check("another window of it: still, with one timer, a new session", (said(), len(timers)), (["appkeys 1 2 Helio Glass"] * 2, 1))
keys.closed("b")
check("the window before it closes: nothing", said(), [])
keys.closed("c")
second()
check("its own closes: off, and the timer ends", (said(), len(timers)), (["appkeys 0"], 0))
keys.activated(window("b", "helioglass"))
keys.activated(window("a", "org.kde.konsole"))
check("from it to another app: on, then off", said(), ["appkeys 1 3 Helio Glass", "appkeys 0"])
keys.activated(window("b", "helioglass"))
keys.none()
second()
check("no window active: off", (said(), len(timers)), (["appkeys 1 4 Helio Glass", "appkeys 0"], 0))
keys.activated(window("d", "odd"))
keys.activated(window("e", "nobody"))
check("another word, or no desktop file: Frametop's", said(), [])
switch(**{"org.kde.konsole": True, "com.brave.Browser": True, "nobody": True})
check("a window with no desktop file, switched on by its app id while it's typed in: its own at once", said(), ["appkeys 1 5 nobody"])
keys.activated(window("a", "org.kde.konsole"))
keys.activated(window("f", "brave-browser"))
check("switched on: an app that never asked, and one listed by its desktop file, not its window's id", said(),
      ["appkeys 1 6 Konsole", "appkeys 1 7 Brave"])
switch()
second()
check("taken off the list while it's typed in: Frametop's at once", (said(), len(timers)), (["appkeys 0"], 0))
keys.changed()
check("...and said once", said(), [])
keys.activated(window("b", "helioglass"))
switch(helioglass=False)
check("switched off, though it asks: Frametop's", said(), ["appkeys 1 8 Helio Glass", "appkeys 0"])
switch()
check("back on the default: its own again", said(), ["appkeys 1 9 Helio Glass"])
keys.closed("b")
switch(helioglass=True)
check("closed: a switch changes nothing", said(), ["appkeys 0"])
relay.close()
keys.activated(window("b", "helioglass"))
check("no relay to hear it: no error", keys.window, "b")

sys.exit(1 if failed else 0)
