"""The grip of a controller that holds a panel, for ft-screens: squeezed, the controller's aim turns
the panel in place (screens/holdturn.h).

SteamVR's laser tells a panel of the trigger, the stick and its click, and not of the grip, so ft-screens
asks for it: "holdgrip left|right" to the relay as a bar is pressed and twice a second while the panel
is held, "holdgrip off" as it ends. The controller reader (game_pause.py, vrserver's web socket) then
sends it "holdgrip left|right 1|0", on each change and every REPEAT.
"""
SIDES = ("left", "right")
LAPSE = 2.0  # ft-screens went away mid-hold: nobody is asking any more
SQUEEZED, LET_GO = 0.9, 0.5  # of its travel: a hand that only holds the controller squeezes a little
REPEAT = 0.1  # said again this often: ft-screens takes silence for a grip let go (holdturn.h's kStaleMs)


class Asked:
    """Which controller's grip ft-screens wants, as it says it."""

    def __init__(self):
        self.want = (None, 0.0)  # (side, until): one value, since the relay sets it and the reader's thread reads it

    def word(self, word, now):
        """ft-screens' word. True if the reader has something new to do."""
        was = self.side(now)
        self.want = (word, now + LAPSE) if word in SIDES else (None, 0.0)
        return self.side(now) != was

    def side(self, now):
        side, until = self.want
        return side if now < until else None


class Said:
    """What the reader says of one hold's grip."""

    def __init__(self):
        self.down, self.last, self.at = False, None, 0.0

    def message(self, side, squeeze, now):
        """The line for ft-screens, or None. squeeze: 0 to 1."""
        self.down = squeeze >= (LET_GO if self.down else SQUEEZED)
        line = f"holdgrip {side} {self.down:d}"
        if line == self.last and now - self.at < REPEAT:
            return None
        self.last, self.at = line, now
        return line
