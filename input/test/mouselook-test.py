#!/usr/bin/env python3
"""Offline test of the mouse lock's relay side (issue 149): while ft-screens says a game holds the mouse
("mouselook 1"), motion and buttons go to KWin's EIS and the laser stays put; else they drive the laser as
always, and a button comes up where it went down. The helper's socket and the EIS sender are recorders.

  input/test/mouselook-test.py
"""
import importlib.util
import os
import sys
os.environ["FT_KWIN_EI"] = "0"  # the relay's sender stays off the live desktop's KWin

HERE = os.path.dirname(os.path.abspath(__file__))
relay_path = os.path.join(HERE, "..", "input-relay.py")
src = open(relay_path).read().replace('"\\0frametop_relay"', f'"\\0ft_mouselook_test_{os.getpid()}"')
relay = importlib.util.module_from_spec(importlib.util.spec_from_loader("relay", loader=None))
relay.__file__ = os.path.abspath(relay_path)
sys.path.insert(0, os.path.dirname(os.path.abspath(relay_path)))
exec(compile(src, relay_path, "exec"), relay.__dict__)

failures = []


def check(label, got, want):
    ok = got == want
    print(("ok    " if ok else "FAIL  ") + label + ("" if ok else f": got {got!r}, want {want!r}"), flush=True)
    if not ok:
        failures.append(label)


class Helper:
    def __init__(self):
        self.sent = []

    def sendto(self, data, addr):
        self.sent.append(data.decode())


class Ei:
    def __init__(self):
        self.sent, self.up = [], True

    def motion(self, dx, dy):
        if self.up:
            self.sent.append(("motion", dx, dy))
        return self.up

    def button(self, code, pressed):
        if self.up:
            self.sent.append((code, bool(pressed)))
        return self.up


class Host:
    """What of Relay look_to and press_to use."""
    LOOK_BUTTONS = relay.Relay.LOOK_BUTTONS
    look_to, press_to = relay.Relay.look_to, relay.Relay.press_to

    def __init__(self):
        self.kwin_ei, self.look_until = Ei(), 0.0


def pointer(look):
    host = Host()
    host.look_until = float("inf") if look else 0.0
    lease = relay.PointerLease()
    lease.look_to, lease.press_to = host.look_to, host.press_to
    lease.configure(True, 0.03, 3600.0, 40, False)
    p = lease.current
    p.sock = Helper()
    p.action("pointer_toggle", 1, 10.0)  # awake
    p.sock.sent.clear()
    return p, host, p.sock.sent, host.kwin_ei.sent


def move(p, dx, dy, now):
    p.motion(relay.REL_X, dx, now)
    p.motion(relay.REL_Y, dy, now)
    p.flush(now)


p, host, laser, game = pointer(look=False)
move(p, 10, -5, 10.0)
p.action("left", 1, 10.1)
p.action("left", 0, 10.2)
check("no lock: the laser moves and clicks", (laser, game), (["move -0.3000 0.1500", "btn trigger 1", "btn trigger 0"], []))

p, host, laser, game = pointer(look=True)
move(p, 10, -5, 10.0)
move(p, 3, 4, 10.1)
check("a game holds the mouse: it gets the counts as they are", game, [("motion", 10, -5), ("motion", 3, 4)])
check("...and the laser stays, the helper hearing once that the mouse is in use",
      [[float(v) for v in m.split()[1:]] for m in laser if m.startswith("move")], [[0.0, 0.0]])
move(p, 1, 0, 10.7)
check("...and again half a second on", len(laser), 2)

p, host, laser, game = pointer(look=True)
for name, value in (("right", 1), ("left", 1), ("left", 0), ("right", 0), ("back", 1), ("back", 0), ("middle", 1), ("middle", 0)):
    p.action(name, value, 10.0)
check("its buttons too, two down at once", game,
      [(relay.BTN_RIGHT, True), (relay.BTN_LEFT, True), (relay.BTN_LEFT, False), (relay.BTN_RIGHT, False),
       (relay.BTN_SIDE, True), (relay.BTN_SIDE, False), (relay.BTN_MIDDLE, True), (relay.BTN_MIDDLE, False)])
check("...none on the laser", laser, [])

p, host, laser, game = pointer(look=False)
p.action("left", 1, 10.0)
host.look_until = float("inf")  # that click is what made the game take the mouse
p.action("left", 0, 10.1)
check("a click under way as the game takes the mouse ends on the laser", (laser, game), (["btn trigger 1", "btn trigger 0"], []))
p.action("right", 1, 10.2)
host.look_until = 0.0
p.action("right", 0, 10.3)
check("...and one under way as it lets go ends in the game", (laser[2:], game),
      ([], [(relay.BTN_RIGHT, True), (relay.BTN_RIGHT, False)]))

p, host, laser, game = pointer(look=True)
p.action("left", 1, 10.0)
p.stand_down()
check("paused with a button down in the game: it comes up", (game[-1], p.look_down), ((relay.BTN_LEFT, False), set()))

p, host, laser, game = pointer(look=True)
host.kwin_ei.up = False
move(p, 10, 0, 10.0)
p.action("left", 1, 10.1)
p.action("left", 0, 10.2)
check("no EIS: the laser, as without a lock", (laser, game), (["move -0.3000 0.0000", "btn trigger 1", "btn trigger 0"], []))

check("the action needs no pointer mode, and is ft-screens'", (relay.needs_pointer("mouse_lock"), relay.known_action("mouse_lock"),
                                                              relay.SCREENS_ACTIONS["mouse_lock"]), (False, True, b"mouselock toggle"))

print(f"{len(failures)} failed" if failures else "all passed")
sys.exit(1 if failures else 0)
