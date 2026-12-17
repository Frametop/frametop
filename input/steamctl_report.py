"""The 2026 Steam Controller's input report (USB 28de:1302, Bluetooth 28de:1303).

The layout follows SDL's driver (src/joystick/hidapi/SDL_hidapi_steam_triton.c, zlib licence) and was
checked button by button on a real controller over Bluetooth (2026-12-17): report 0x45, 45 bytes after
its id, about 133 a second. SDL's names for View and Menu are the other way round from the
controller's own buttons. Pure and standard library only. Users: steamctl.py.
"""
import struct
from typing import NamedTuple

VENDOR, PRODUCT_BLUETOOTH = 0x28DE, 0x1303

# The report without its id: sequence, buttons, both triggers, both sticks, each pad's x, y and
# pressure. The motion sensors (a clock, acceleration, turn rates) follow.
_STATE = struct.Struct("<BI2h4h2hH2hH")
CONTROLS = slice(1, _STATE.size)  # what a person does: all but the sequence, without the sensors

BITS = {"a": 0x1, "b": 0x2, "x": 0x4, "y": 0x8, "quick": 0x10, "r3": 0x20, "menu": 0x40, "r4": 0x80,
        "r5": 0x100, "r1": 0x200, "dpad_down": 0x400, "dpad_right": 0x800, "dpad_left": 0x1000,
        "dpad_up": 0x2000, "view": 0x4000, "l3": 0x8000, "steam": 0x10000, "l4": 0x20000, "l5": 0x40000,
        "l1": 0x80000, "right_pad": 0x400000, "left_pad": 0x4000000}
RIGHT_TOUCH, LEFT_TOUCH = 0x200000, 0x2000000
# The triggers press by how far they're pulled: their own bits come only at the very end.
TRIGGER_PRESS, TRIGGER_RELEASE = 13000, 8000
BUTTONS = (*BITS, "l2", "r2")


class Pad(NamedTuple):
    touched: bool
    x: int  # -32768 left to 32767 right
    y: int  # ...and bottom to top
    pressure: int


class Stick(NamedTuple):
    x: int  # -32768 left to 32767 right
    y: int  # ...and bottom to top


class State(NamedTuple):
    bits: int
    left_trigger: int
    right_trigger: int
    left: Pad
    right: Pad
    left_stick: Stick = Stick(0, 0)
    right_stick: Stick = Stick(0, 0)

    def pressed(self, before=frozenset()):
        """The names of the buttons down. before: those down until now (a trigger lets go lower
        than it presses)."""
        down = {name for name, bit in BITS.items() if self.bits & bit}
        for name, pull in (("l2", self.left_trigger), ("r2", self.right_trigger)):
            if pull >= (TRIGGER_RELEASE if name in before else TRIGGER_PRESS):
                down.add(name)
        return frozenset(down)


def parse(payload):
    """A report without its id as a State, or None if it's too short to be one."""
    if len(payload) < _STATE.size:
        return None
    (_seq, bits, lt, rt, lx, ly, rx, ry, lpx, lpy, lpp, rpx, rpy, rpp) = _STATE.unpack_from(payload)
    return State(bits, lt, rt, Pad(bool(bits & LEFT_TOUCH), lpx, lpy, lpp),
                 Pad(bool(bits & RIGHT_TOUCH), rpx, rpy, rpp), Stick(lx, ly), Stick(rx, ry))
