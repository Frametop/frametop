"""A Steam Controller trackpad as a mouse (PadPointer) and as a wheel (PadScroll).

Pure: steamctl_report.Pad readings in, one per report, mouse counts and wheel notches out. The numbers are
from a recording on a real controller (2026-12-17): a quick swipe crosses the pad in about 0.35 s at
a pressure under 3000, and a thumb pressing the pad down slid up to 5800 of its 65536 units between
its first pressure and the release. Users: steamctl.py.
"""
import math

# Reports are this far apart on the controller. They arrive in pairs over Bluetooth, so the times
# they're read at say nothing about a finger's speed.
REPORT_S = 0.0075
COUNTS_PER_UNIT = 1 / 40  # across the whole pad: 1638 mouse counts, 49 degrees at the default speed
SLOW, FAST = 8000.0, 150000.0  # units a second
SLOW_GAIN, FAST_GAIN = 0.5, 1.6  # fine under SLOW, long reaches over FAST
FIRM = 4000  # pressure past which the thumb is pressing, not moving
# How far the thumb goes before the pointer does, so a click lands where it aimed: as it touches down
# (it rolls flat), while it presses (past that it's a drag), and as it lets go after a press.
LAND, DRAG, LIFT = 1500, 6500, 2500  # units
NOTCH = 5000  # units a wheel notch


class PadPointer:
    def __init__(self, speed=1.0):
        self.speed = speed
        self.last = None  # (x, y) the motion is measured from; None with no finger on it
        self.pressing = False
        self.hold = None  # (x, y, how far): the pointer stays until the thumb is that far from there
        self.rest = [0.0, 0.0]  # the part of a count not sent yet

    def lift(self):
        self.last = self.hold = None
        self.pressing = False
        self.rest = [0.0, 0.0]

    def feed(self, pad, clicked):
        """(right, down) in whole mouse counts since the last reading."""
        if not pad.touched:
            self.lift()
            return 0, 0
        pressing = clicked or pad.pressure >= FIRM
        if self.last is None or pressing != self.pressing:
            self.hold = (pad.x, pad.y, DRAG if pressing else LAND if self.last is None else LIFT)
            self.pressing = pressing
        before, self.last = self.last, (pad.x, pad.y)
        if self.hold is not None:
            if math.hypot(pad.x - self.hold[0], pad.y - self.hold[1]) > self.hold[2]:
                self.hold = None  # from here on, without a jump
            return 0, 0
        dx, dy = pad.x - before[0], pad.y - before[1]
        along = min(1.0, max(0.0, (math.hypot(dx, dy) / REPORT_S - SLOW) / (FAST - SLOW)))
        gain = (SLOW_GAIN + (FAST_GAIN - SLOW_GAIN) * along) * COUNTS_PER_UNIT * self.speed
        self.rest[0] += dx * gain
        self.rest[1] -= dy * gain  # the pad's y goes up, a mouse's down
        out = int(self.rest[0]), int(self.rest[1])
        self.rest[0] -= out[0]
        self.rest[1] -= out[1]
        return out


class PadScroll:
    def __init__(self):
        self.last = None

    def feed(self, pad, clicked):
        """(up, right) in whole notches since the last reading."""
        if not pad.touched or clicked or pad.pressure >= FIRM:
            self.last = None
            return 0, 0
        if self.last is None:
            self.last = [pad.x, pad.y]
            return 0, 0
        right, up = int((pad.x - self.last[0]) / NOTCH), int((pad.y - self.last[1]) / NOTCH)
        # One way at a time: a thumb's arc would scroll sideways too.
        if abs(up) >= abs(right):
            right = 0
        else:
            up = 0
        if up or right:  # what's short of a notch stays, along the way it goes
            self.last = [pad.x, self.last[1] + up * NOTCH] if up else [self.last[0] + right * NOTCH, pad.y]
        return up, right
