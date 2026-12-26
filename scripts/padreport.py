"""What scripts/pad-report.py makes of a gamepad recording: presses at the pad, the same presses at
Steam's virtual pad (what the game reads), and the game's GPU work. Pure and standard library only.

A press can go missing in two places. Steam can fail to pass it on: it's at the pad and not at the
virtual one. Or the game can stall: the press goes down and comes up again while the game does no
work, so a game that looks at its pad once a frame never sees it.
"""
from typing import NamedTuple

FACE = ("a", "b", "x", "y", "l1", "r1", "l2", "r2", "up", "down", "left", "right")  # what's compared, by its place on the pad
MATCH_BEFORE, MATCH_AFTER = 0.02, 0.5  # s: the virtual pad's press comes this close to the pad's
STALL = 0.05  # s without any GPU work of the game's: three frames at 60

# evdev's codes, as Steam's virtual pad and the kernel's own drivers use them
KEYS = {0x130: "a", 0x131: "b", 0x133: "x", 0x134: "y", 0x136: "l1", 0x137: "r1",
        0x220: "up", 0x221: "down", 0x222: "left", 0x223: "right"}
TRIGGERS = {0x02: "l2", 0x05: "r2"}
HID_TRIGGERS = {0x0A: "l2", 0x09: "r2"}  # a pad with these (an 8BitDo over Bluetooth) has its right stick on the two above
HATS = {0x10: ("left", "right"), 0x11: ("up", "down")}
TRIGGER_DOWN = 0.3  # ...of its travel

_DUALSENSE_HAT = ({"up"}, {"up", "right"}, {"right"}, {"down", "right"}, {"down"}, {"down", "left"}, {"left"}, {"up", "left"})


def dualsense(data):
    """The buttons down in a DualSense's hidraw report, by their places (cross is a), or None."""
    if len(data) >= 12 and data[0] == 0x31:  # Bluetooth
        body = data[2:]
    elif len(data) >= 11 and data[0] == 0x01:  # USB
        body = data[1:]
    else:
        return None
    first, second = body[7], body[8]
    down = set(_DUALSENSE_HAT[first & 0xF]) if first & 0xF < 8 else set()
    down |= {name for bit, name in ((0x10, "x"), (0x20, "a"), (0x40, "b"), (0x80, "y")) if first & bit}
    down |= {name for bit, name in ((0x1, "l1"), (0x2, "r1")) if second & bit}
    down |= {name for name, pull in (("l2", body[4]), ("r2", body[5])) if pull >= 255 * TRIGGER_DOWN}
    return frozenset(down)


def steam_controller(names):
    """...in a Steam Controller's (steamctl_report.State.pressed())."""
    named = {f"dpad_{d}": d for d in ("up", "down", "left", "right")}
    return frozenset(named.get(n, n) for n in names) & frozenset(FACE)


class Evdev:
    """The buttons down on an evdev pad. trigger_max: {axis code: its largest value}, of the trigger axes it has."""

    def __init__(self, trigger_max=None):
        self.trigger_max = trigger_max or {}
        self.triggers = HID_TRIGGERS if HID_TRIGGERS.keys() & self.trigger_max.keys() else TRIGGERS
        self.down = set()

    def feed(self, etype, code, value):
        if etype == 1 and code in KEYS:
            self._set(KEYS[code], value)
        elif etype == 3 and code in self.triggers and self.trigger_max.get(code):
            self._set(self.triggers[code], value >= self.trigger_max[code] * TRIGGER_DOWN)
        elif etype == 3 and code in HATS:
            low, high = HATS[code]
            self._set(low, value < 0)
            self._set(high, value > 0)
        return frozenset(self.down)

    def _set(self, name, on):
        (self.down.add if on else self.down.discard)(name)


class Press(NamedTuple):
    name: str
    at: float
    up: float  # when it came up


class Presses:
    """Presses from a device's successive states."""

    def __init__(self):
        self.done, self._down = [], {}

    def feed(self, down, now):
        for name in [n for n in self._down if n not in down]:
            self.done.append(Press(name, self._down.pop(name), now))
        for name in down:
            self._down.setdefault(name, now)

    def end(self, now):
        self.feed(frozenset(), now)
        return sorted(self.done, key=lambda p: p.at)


class Matched(NamedTuple):
    pairs: list  # (the pad's press, Steam's)
    lost: list  # the pad's that Steam never gave
    extra: list  # Steam's with none at the pad


def match(pad, steam):
    """Each press at the pad with the next one of the same button at Steam's pad."""
    left, pairs, lost = list(steam), [], []
    for p in pad:
        got = next((s for s in left if s.name == p.name and p.at - MATCH_BEFORE <= s.at <= p.at + MATCH_AFTER), None)
        if got is None:
            lost.append(p)
        else:
            left.remove(got)
            pairs.append((p, got))
    return Matched(pairs, lost, left)


def stalls(work, least=STALL):
    """[(from, to)] with no GPU work of the game's, from the times some was seen."""
    return [(a, b) for a, b in zip(work, work[1:]) if b - a >= least]


def swallowed(presses, gaps):
    """The presses that went down and came up again inside one stall."""
    return [p for p in presses if any(a < p.at and p.up < b for a, b in gaps)]


def percentile(values, p):
    ordered = sorted(values)
    return ordered[min(len(ordered) - 1, int(p * len(ordered)))] if ordered else 0.0


def summary(pad, steam, work, start, end):
    """The report's lines. pad and steam: Presses' lists; work: when the game's GPU time went up."""
    m, gaps = match(pad, steam), stalls(work)
    late = [s.at - p.at for p, s in m.pairs]
    held = [s.up - s.at for s in steam]
    ate = swallowed(steam, gaps)

    def ms(v):
        return f"{v * 1000:.0f} ms"

    def when(p):
        return f"{p.name} at {p.at - start:.2f} s, held {ms(p.up - p.at)}"

    lines = [f"recorded {end - start:.0f} s",
             f"presses at the pad: {len(pad)}; at Steam's virtual pad: {len(steam)}",
             f"never passed on by Steam: {len(m.lost)}",
             *("  " + when(p) for p in m.lost),
             f"at Steam's pad with none at the pad: {len(m.extra)}",
             *("  " + when(p) for p in m.extra)]
    if late:
        lines.append(f"Steam's delay: middle {ms(percentile(late, .5))}, 95% within {ms(percentile(late, .95))}, longest {ms(max(late))}")
    if held:
        lines.append(f"shortest press at Steam's pad: {ms(min(held))}")
    if not work:
        return [*lines, "the game's GPU work: none seen (no Steam game found, or it drew nothing)"]
    between = [b - a for a, b in zip(work, work[1:])]
    lines.append(f"the game's GPU work: middle gap {ms(percentile(between, .5))}, 99% within {ms(percentile(between, .99))}, "
                 f"longest {ms(max(between, default=0))}")
    lines.append(f"stalls of {ms(STALL)} or more: {len(gaps)}")
    lines += [f"  at {a - start:.2f} s for {ms(b - a)}" for a, b in gaps[:40]]
    lines.append(f"presses that came and went inside a stall: {len(ate)}")
    lines += ["  " + when(p) for p in ate]
    return lines
