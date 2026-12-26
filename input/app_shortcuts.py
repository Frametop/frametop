"""Whether Super's shortcuts belong to the focused app (the input relay runs it;
docs/floating-windows.md, "Apps with their own shortcuts").

ft-floatd says such an app's window has KWin focus ("appkeys 1 SESSION NAME", float/ft_appkeys.py).
While that window is actively focused and typed in, Super shortcuts and Super+mouse go to the app.
Clicking anywhere outside it — another app, the desktop wallpaper, or empty space — gives keyboard
input and shortcuts right back to Frametop.
"""

LAPSE = 5.0  # ft-floatd renews its "appkeys 1" every second; the shortcuts are Frametop's again this long after
RENEW = 1.0  # ft-floatd hears that often that they're the app's (it lets go by itself: ft_appmouse.LAPSE)


class AppShortcuts:
    """tell(owned) tells ft-floatd whether the shortcuts are the focused app's."""

    def __init__(self, tell):
        self.tell = tell
        self.until = 0.0  # such an app's window has KWin focus until then (LAPSE)
        self.told, self.told_at = False, 0.0

    def said(self, on, now):
        """ft-floatd's word."""
        self.until = now + LAPSE if on else 0.0

    def update(self, now, owned):
        """Each turn of the loop. owned: such an app's window is actively focused and typed in now."""
        if owned != self.told or (owned and now >= self.told_at + RENEW):
            self.told, self.told_at = owned, now
            self.tell(owned)
