"""A Steam Controller's trackpads and sticks as a mouse (PadPointer, StickMouse), a wheel (PadWheel)
and a d-pad (directions), the ways Steam's Desktop Layout can use them (steamctl_desk.py).

Pure: readings in, one per report, mouse counts and wheel notches out. The numbers are
from a recording on a real controller (2026-12-17): a quick swipe crosses the pad in about 0.35 s at
a pressure under 3000, and a thumb pressing the pad down slid up to 5800 of its 65536 units between
its first pressure and the release. Users: steamctl_desk.py.
"""
import collections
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
WHEEL_CENTRE = 6000  # a circular wheel's thumb this near the middle turns nothing
STICK_DEADZONE = 5000
STICK_COUNTS_S = 1600  # mouse counts a second with a stick all the way over, at speed 1


class PadPointer:
    """A pad as a mouse. Each controller's own tuning (the Pointer page's Speed per device,
    conf/ft_device_tuning.py): speed; land, the units a thumb goes after touching down before the
    pointer moves; guard, the reports its motion is held back, and dropped when the thumb lifts
    before they're up, so the roll of a thumb letting go doesn't move the pointer off what it was
    about to click; smooth, the reports its motion is averaged over."""

    def __init__(self, speed=1.0, land=LAND, guard=0, smooth=0):
        self.speed, self.land, self.guard, self.smooth = speed, land, guard, smooth
        self.last = None  # (x, y) the motion is measured from; None with no finger on it
        self.pressing = False
        self.hold = None  # (x, y, how far): the pointer stays until the thumb is that far from there
        self.rest = [0.0, 0.0]  # the part of a count not sent yet
        self.average = [0.0, 0.0]  # smooth's
        self.held = collections.deque()  # guard's: the last readings' counts, not sent yet

    def lift(self):
        self.last = self.hold = None
        self.pressing = False
        self.rest = [0.0, 0.0]
        self.average = [0.0, 0.0]
        self.held.clear()  # the thumb's roll off the pad: never sent

    def feed(self, pad, clicked):
        """(right, down) in whole mouse counts since the last reading."""
        if not pad.touched:
            self.lift()
            return 0, 0
        pressing = clicked or pad.pressure >= FIRM
        if self.last is None or pressing != self.pressing:
            self.hold = (pad.x, pad.y, DRAG if pressing else self.land if self.last is None else LIFT)
            self.pressing = pressing
        before, self.last = self.last, (pad.x, pad.y)
        if self.hold is not None:
            if math.hypot(pad.x - self.hold[0], pad.y - self.hold[1]) > self.hold[2]:
                self.hold = None  # from here on, without a jump
            return self.later(0.0, 0.0)
        dx, dy = pad.x - before[0], pad.y - before[1]
        along = min(1.0, max(0.0, (math.hypot(dx, dy) / REPORT_S - SLOW) / (FAST - SLOW)))
        gain = (SLOW_GAIN + (FAST_GAIN - SLOW_GAIN) * along) * COUNTS_PER_UNIT * self.speed
        return self.later(dx * gain, -dy * gain)  # the pad's y goes up, a mouse's down

    def later(self, right, down):
        """This reading's counts after smooth and guard: what goes out now."""
        if self.smooth > 0:
            share = 1 / (1 + self.smooth)
            self.average[0] += (right - self.average[0]) * share
            self.average[1] += (down - self.average[1]) * share
            right, down = self.average
        self.rest[0] += right
        self.rest[1] += down
        out = int(self.rest[0]), int(self.rest[1])
        self.rest[0] -= out[0]
        self.rest[1] -= out[1]
        if self.guard <= 0:
            return out
        self.held.append(out)
        if len(self.held) <= self.guard:
            return 0, 0
        return self.held.popleft()


class PadWheel:
    """A pad or stick as Steam's scroll wheel: notches forward (clockwise, or down and to the right
    for a swipe) and back. kind 0 is circular, 1 a horizontal swipe, 2 a vertical one (Steam's
    "scroll_type"); step the degrees of a circle or the pad units a notch takes."""

    def __init__(self, kind=0, step=16.0, invert=False):
        self.kind, self.step, self.invert = kind, step, invert
        self.last = None

    def feed(self, x, y, touched, still=False):
        """Notches since the last reading: + forward, - back. still: pressed, so it doesn't turn."""
        if not touched or still or (self.kind == 0 and math.hypot(x, y) < WHEEL_CENTRE):
            self.last = None
            return 0
        here = math.degrees(math.atan2(y, x)) if self.kind == 0 else x if self.kind == 1 else -y
        if self.last is None:
            self.last = here
            return 0
        moved = here - self.last
        if self.kind == 0:
            moved = -((moved + 180) % 360 - 180)  # clockwise is forward, across the wrap
        notches = int(moved / self.step)
        if notches:
            self.last += (-notches if self.kind == 0 else notches) * self.step
        return -notches if self.invert else notches


class StickMouse:
    """A stick, or a pad as one, moving the pointer at a speed by how far it's pushed (Steam's
    joystick mouse): mouse counts each reading, out of (x, y) from -32768 to 32767, y up."""

    def __init__(self, speed=1.0, deadzone=STICK_DEADZONE):
        self.speed, self.deadzone = speed, deadzone
        self.rest = [0.0, 0.0]

    def feed(self, x, y, active=True):
        far = math.hypot(x, y)
        if not active or far <= self.deadzone:
            self.rest = [0.0, 0.0]
            return 0, 0
        push = min(1.0, (far - self.deadzone) / (32767 - self.deadzone))
        per = push * push * STICK_COUNTS_S * REPORT_S * self.speed / far
        self.rest[0] += x * per
        self.rest[1] -= y * per
        out = int(self.rest[0]), int(self.rest[1])
        self.rest[0] -= out[0]
        self.rest[1] -= out[1]
        return out


def directions(x, y, deadzone, overlap=True):
    """The d-pad directions (Steam's "dpad_north", ...) a pad or stick position is in, y up."""
    far = math.hypot(x, y)
    if far <= deadzone:
        return frozenset()
    out = set()
    for name, along, other in (("dpad_north", y, x), ("dpad_south", -y, x), ("dpad_east", x, y), ("dpad_west", -x, y)):
        # the way it points most, and with overlap a second one within 22.5 degrees of a diagonal
        if along > 0 and along >= (abs(other) * 0.4142 if overlap else abs(other)):
            out.add(name)
    return frozenset(out)
