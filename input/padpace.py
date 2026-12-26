"""Keeping a gamepad's quick presses apart, for exclusive gamepad mode (vrpad.py).

The controller reader (game_pause.py) gets vrserver's messages in batches, and after a busy moment a
batch can hold a button's release and its next press. Said as one state, the two cancel out and the
game never sees the second press (a double jump in Hollow Knight). So merge() keeps each state in
which something was pressed or let go, and Pace gives those to the pad a frame apart: a game that
looks at its pad once a frame misses a press that comes up in the frame it went down.

A state is vrpad's (buttons, LT, RT, LX, LY, RX, RY).
"""
from collections import deque

HOLD = 0.02  # a button that went down or came up stays so at least this long: a frame at 60 a second, and some
TRIGGER = (30, 128)  # a trigger's (0..255) steps: XInput's threshold, and half (games press at one or the other)


def digital(state):
    """What's pressed in a state: the buttons, and how far each trigger is in, in TRIGGER's steps."""
    return (state[0], *(sum(v >= step for step in TRIGGER) for v in state[1:3]))


def merge(states, state):
    """Add `state` to the list (or deque) `states` waiting to go: in place of the last one, if only a
    stick moved, or a trigger within a step."""
    if states and digital(states[-1]) == digital(state):
        states[-1] = state
    else:
        states.append(state)


class Pace:
    """States on their way to a pad. put() each, and take() those due by now. One that turns something
    back within HOLD of its last change waits, and what comes after it waits behind it; the rest go at
    once, so nothing is late unless it came bunched."""

    def __init__(self):
        self.clear()

    def clear(self, state=(0, 0, 0)):
        """Nothing waits, and the pad has `state` (its digital())."""
        self.waiting = deque()
        self.at = [state[0], *state[1:]]
        self.flipped = {}  # a button's bit, or "lt"/"rt" -> when it last changed on the pad

    def put(self, state):
        merge(self.waiting, state)

    def _changes(self, state):
        new = digital(state)
        bits = new[0] ^ self.at[0]
        out = [1 << n for n in range(bits.bit_length()) if bits >> n & 1]
        return out + [name for name, a, b in zip(("lt", "rt"), new[1:], self.at[1:]) if a != b]

    def due(self):
        """When the next state may go, or None with none waiting."""
        if not self.waiting:
            return None
        return max((self.flipped.get(c, float("-inf")) + HOLD for c in self._changes(self.waiting[0])),
                   default=float("-inf"))

    def take(self, now):
        """The states that may go now, in order."""
        out = []
        while self.waiting and self.due() <= now:
            state = self.waiting.popleft()
            for c in self._changes(state):
                self.flipped[c] = now
            self.at = list(digital(state))
            out.append(state)
        return out
