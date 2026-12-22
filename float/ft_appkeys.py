"""Apps that keep their own Super shortcuts (docs/floating-windows.md, "Apps with their own shortcuts").

An app whose desktop file says

    X-Frametop-Shortcuts=app

gets every Super combination while one of its windows has the keyboard, on a screen or floating: Super+Space
opens its launcher, say, not frunner. ft-floatd hears from KWin which window is active, and tells the input
relay with "appkeys 1", again every second while it lasts, and "appkeys 0" when it ends. The relay lets go of it
by itself when that stops, so a dead ft-floatd can't keep Frametop's shortcuts away.
"""
import socket

RELAY = "\0frametop_relay"
ENTRY_KEY = "X-Frametop-Shortcuts"
RENEW_SECONDS = 1


def keeps_its_own(info):
    """Whether an app's desktop file (a DesktopAppInfo, or None) asks for its own shortcuts."""
    return info is not None and (info.get_string(ENTRY_KEY) or "").strip().lower() == "app"


class AppKeys:
    """Which app's window is active, as far as the shortcuts go. entry(app id, class) gives its desktop file;
    every(seconds, fn) calls fn until it returns False."""

    def __init__(self, entry, every, log, address=RELAY):
        self.entry, self.every, self.log, self.address = entry, every, log, address
        self.window = None     # the active window's id, when its app keeps its shortcuts
        self.renewing = False
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM | socket.SOCK_NONBLOCK)

    def tell(self, on):
        try:
            self.sock.sendto(b"appkeys 1" if on else b"appkeys 0", self.address)
        except OSError:
            pass  # the relay is restarting: the next one comes in a second

    def activated(self, ev):
        """KWin made a window active (the script's "activated")."""
        app, cls = ev.get("app", ""), ev.get("cls", "")
        if not keeps_its_own(self.entry(app, cls)):
            self.none()
            return
        if self.window is None:
            self.log(f"{app or cls} has the keyboard: Super's shortcuts are its own")
        self.window = ev.get("id", "")
        self.tell(True)
        if not self.renewing:
            self.renewing = True
            self.every(RENEW_SECONDS, self.renew)

    def none(self):
        """No window is active, or one whose app leaves the shortcuts to Frametop."""
        if self.window is None:
            return
        self.window = None
        self.tell(False)
        self.log("Super's shortcuts are Frametop's again")

    def closed(self, wid):
        if self.window is not None and wid == self.window:
            self.none()

    def renew(self):
        self.renewing = self.window is not None
        if self.renewing:
            self.tell(True)
        return self.renewing
