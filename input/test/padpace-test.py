#!/usr/bin/env python3
"""padpace: a gamepad's quick presses each reach the game (exclusive gamepad mode). No devices.

  input/test/padpace-test.py
"""
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import padpace  # noqa: E402
import vrpad  # noqa: E402

HOLD = padpace.HOLD
A, B = vrpad.PAD_A, vrpad.PAD_B
failures = []


def check(label, got, want):
    ok = got == want
    print(("ok    " if ok else "FAIL  ") + label + ("" if ok else f": got {got!r}, want {want!r}"), flush=True)
    if not ok:
        failures.append(label)


def st(buttons=0, lt=0, rt=0, lx=0):
    return (buttons, lt, rt, lx, 0, 0, 0)


def merged(*states):
    out = []
    for s in states:
        padpace.merge(out, s)
    return out


check("a release and a press are two states", merged(st(A), st(), st(A)), [st(A), st(), st(A)])
check("a stick on its way is one", merged(st(A, lx=1), st(A, lx=2), st(A, lx=3)), [st(A, lx=3)])
check("a trigger let go and pulled again keeps its bottom", [s[2] for s in merged(st(rt=255), st(rt=90), st(rt=0), st(rt=60), st(rt=255))],
      [255, 90, 0, 60, 255])
check("...and moving within a step is one state", merged(st(rt=200), st(rt=255)), [st(rt=255)])

p = padpace.Pace()
p.put(st(A))
check("a press goes at once", (p.take(1.0), p.due()), ([st(A)], None))
p.put(st())
p.put(st(A))
check("let go and pressed again, bunched: the release a HOLD after the press", (p.take(1.0), p.due()), ([], 1.0 + HOLD))
check("...then the release", p.take(1.0 + HOLD), [st()])
check("...and the press a HOLD after that", (p.take(1.0 + HOLD), p.take(1.0 + 2 * HOLD), p.due()), ([], [st(A)], None))
p.put(st())
check("a release long after the press: at once", p.take(5.0), [st()])
p.put(st(A))
p.put(st(A | B))
p.take(6.0)
check("different buttons don't wait for each other", (p.at[0], p.due()), (A | B, None))
p.put(st(B))
p.put(st(B, lx=9))
p.put(st(B, lx=20))
check("a stick moving behind a wait goes with it, at its latest", (p.take(6.0), p.take(6.0 + HOLD)), ([], [st(B, lx=20)]))
p.put(st())
p.clear()
check("cleared: nothing waits, and the pad has nothing", (p.due(), p.at), (None, [0, 0, 0]))


# ---- the mode: what the pad gets, with the relay's timers
class Pad:
    def __init__(self):
        self.sent = []

    def send(self, state):
        self.sent.append(state)

    def close(self):
        pass


pad = Pad()
mode = vrpad.GamepadMode(lambda m: None, lambda to, m: None, lambda identity: pad, lambda on: None, sound=False)
mode.screens_word("game", 10.0)
mode.reader_state(st(), 10.1)
for s in (st(A), st(), st(A)):   # a double jump the reader said all at once
    mode.reader_state(s, 10.2)
now, waits = 10.2, []
while mode.pace.due() is not None and len(waits) < 9:
    waits.append(round(mode.timeout(now), 3))
    now += mode.timeout(now)
    mode.tick(now)
check("a double jump that came at once: press, release, press on the pad", pad.sent, [st(), st(A), st(), st(A)])
check("...with the relay waking for each", waits, [HOLD, HOLD])
mode.reader_state(st(), now)
mode.reader_state(st(A), now)
mode.stop("test")
check("the mode ending drops what waits and lets go", (pad.sent[-1], mode.pace.due()), (vrpad.NEUTRAL, None))

print("padpace-test: " + ("ok" if not failures else f"{len(failures)} failed"))
sys.exit(bool(failures))
