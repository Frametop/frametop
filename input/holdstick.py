"""The thumbstick of a controller that holds a panel, for ft-screens: the stick turns the panel
(screens/holdturn.h).

SteamVR's laser gives a panel only the wheel's whole notches, so ft-screens asks for the stick itself:
"holdstick left|right" to the relay as the hold starts and twice a second while it lasts, "holdstick off"
as it ends. The controller reader (game_pause.py, vrserver's web socket) then sends it
"holdstick left|right X Y", each -1 to 1, on each change and every REPEAT.
"""
SIDES = ("left", "right")
LAPSE = 2.0  # ft-screens went away mid-hold: nobody is asking any more
REPEAT = 0.1  # said again this often: ft-screens stops turning when it hears nothing (holdturn.h's kStaleMs)


class Asked:
    """Which stick ft-screens wants, as it says it."""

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
    """What the reader says of one hold's stick."""

    def __init__(self):
        self.last, self.at = None, 0.0

    def message(self, side, state, now):
        """The line for ft-screens, or None. state: PadReader.state's (buttons, LT, RT, LX, LY, RX, RY)."""
        x, y = state[3:5] if side == "left" else state[5:7]
        line = f"holdstick {side} {x / 32767:.3f} {y / 32767:.3f}"
        if line == self.last and now - self.at < REPEAT:
            return None
        self.last, self.at = line, now
        return line
