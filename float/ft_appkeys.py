"""Apps that get the keyboard shortcuts while they're focused (docs/floating-windows.md, "Apps with their own
shortcuts"; conf/ft_shortcut_focus.py has the list).

An app is on the list by the user's switch (Frametop Settings, or its window's bar menu), or, without one, when its
desktop file says

    X-Frametop-Shortcuts=app

It gets every key combination while one of its windows has the keyboard, on a screen or floating: Super+Space opens
its launcher, say, not frunner. ft-floatd hears from KWin which window is active, and tells the input relay with
"appkeys 1 SESSION NAME", again every second while it lasts, and "appkeys 0" when it ends. The relay lets go of it by
itself when that stops, so a dead ft-floatd can't keep Frametop's shortcuts away. SESSION is another number each time
such a window gets the keyboard. NAME is the app's, for the pill that says whose they are.
"""
import os
import socket
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.realpath(__file__)), "..", "conf"))
import ft_shortcut_focus as focus  # noqa: E402

RELAY = "\0frametop_relay"
RENEW_SECONDS = 1


def app_of(ev, info):
    """A window's app as the list names it: its desktop file, or its app id or class; "" for one with none."""
    name = (info.get_id() or "").removesuffix(".desktop") if info else ""
    return name or ev.get("app", "") or ev.get("cls", "")


class AppKeys:
    """Which app's window is active, as far as the shortcuts go. entry(app id, class) gives its desktop file;
    rules() the input rules as they are now; every(seconds, fn) calls fn until it returns False."""

    def __init__(self, entry, rules, every, log, address=RELAY):
        self.entry, self.rules, self.every, self.log, self.address = entry, rules, every, log, address
        self.active = None     # the active window, as KWin's script told it
        self.window = None     # its id, when its app gets the shortcuts
        self.name = ""         # ...and the app's name
        self.session = 0       # how many times one has got the keyboard
        self.renewing = False
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM | socket.SOCK_NONBLOCK)

    def tell(self, on):
        try:
            self.sock.sendto(f"appkeys 1 {self.session} {self.name}".encode() if on else b"appkeys 0", self.address)
        except OSError:
            pass  # the relay is restarting: the next one comes in a second

    def state(self, ev):
        """A window's app: (as the list names it, its name, whether it gets the shortcuts)."""
        info = self.entry(ev.get("app", ""), ev.get("cls", ""))
        app = app_of(ev, info)
        asks = info is not None and focus.asks(info.get_string(focus.ENTRY_KEY))
        return app, (info.get_name() if info else "") or app, bool(app) and focus.app_gets(self.rules(), app, asks)

    def saved(self):
        """A bar menu's switch was saved: the relay reads the list again, for the app's panels."""
        try:
            self.sock.sendto(b"shortcuts reload", self.address)
        except OSError:
            pass  # (it's restarting, and reads it then)

    def activated(self, ev):
        """KWin made a window active (the script's "activated")."""
        self.active = ev
        app, name, gets = self.state(ev)
        if not gets:
            self.leave()
            return
        if self.window is None:
            self.log(f"{app} has the keyboard: the shortcuts are its own")
        self.window, self.name = ev.get("id", ""), name
        self.session += 1
        self.tell(True)
        if not self.renewing:
            self.renewing = True
            self.every(RENEW_SECONDS, self.renew)

    def changed(self):
        """The list changed: does the active window's app still get them, or does it now?"""
        if self.active and self.state(self.active)[2] != (self.window is not None):
            self.activated(self.active)

    def none(self):
        """No window is active."""
        self.active = None
        self.leave()

    def leave(self):
        """The shortcuts aren't an app's any more."""
        if self.window is None:
            return
        self.window = None
        self.tell(False)
        self.log("the shortcuts are Frametop's again")

    def closed(self, wid):
        if self.active and wid == self.active.get("id", ""):
            self.none()

    def renew(self):
        self.renewing = self.window is not None
        if self.renewing:
            self.tell(True)
        return self.renewing
