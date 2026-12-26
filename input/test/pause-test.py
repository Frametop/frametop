#!/usr/bin/env python3
"""Offline test of pausing for VR games (input/game_pause.py): the controller gesture, and when
Frametop pauses and resumes by itself. The worker (services, remote desktop, the desktop) and
the controller reader are stubs, the state file is a temporary one, and ft-screens' socket is
renamed, so nothing reaches the live Frametop, SteamVR, or the running relay.

  input/test/pause-test.py
"""
import json
import os
import sys
import shutil
import tempfile
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import game_pause as gp  # noqa: E402

failures = []


def check(label, got, want):
    ok = got == want
    print(("ok    " if ok else "FAIL  ") + label + ("" if ok else f": got {got!r}, want {want!r}"), flush=True)
    if not ok:
        failures.append(label)


# ---------------------------------------------------------------- the gesture
L, R = "left/thumbstick", "right/thumbstick"


def presses(g, events):
    """events: (time, button, down); how many times the gesture went off."""
    return sum(g.feed(b, d, t) for t, b, d in events)


def both(t, hold=0.1, gap=0.02):
    """Both sticks clicked at t (the right one gap later), held for hold."""
    return [(t, L, True), (t + gap, R, True), (t + hold, L, False), (t + hold + gap, R, False)]


g = gp.Gesture((L, R), 2)
check("both sticks twice: goes off", presses(g, both(0) + both(0.3)), 1)
g = gp.Gesture((L, R), 2)
check("both sticks once: nothing", presses(g, both(0)), 0)
g = gp.Gesture((L, R), 2)
check("both sticks twice, 0.9 s apart: nothing", presses(g, both(0) + both(0.9)), 0)
g = gp.Gesture((L, R), 2)
check("left held (sprint), right clicked twice: nothing",
      presses(g, [(0, L, True), (1.0, R, True), (1.1, R, False), (1.3, R, True), (1.4, R, False)]), 0)
g = gp.Gesture((L, R), 2)
check("sticks 0.5 s apart, twice: nothing", presses(g, both(0, gap=0.5, hold=0.6) + both(1.2, gap=0.5, hold=0.6)), 0)
g = gp.Gesture((L, R), 2)
check("three double presses in a row: once", presses(g, both(0) + both(0.3) + both(0.6)), 1)
g = gp.Gesture((L, R), 2)
check("again 2 s later (2026-10-16: resumed, then paused again): ignored",
      presses(g, both(0) + both(0.3) + both(2.0) + both(2.3)), 1)
check("...and says how long after the last one", round(g.ignored, 1), 2.0)
g = gp.Gesture((L, R), 2)
check("again after the cooldown: twice in all",
      presses(g, both(0) + both(0.3) + both(gp.GESTURE_COOLDOWN + 0.5) + both(gp.GESTURE_COOLDOWN + 0.8)), 2)
g = gp.Gesture((L, R), 2)
check("repeated down states count once",
      presses(g, [(0, L, True), (0.01, L, True), (0.02, R, True), (0.03, R, True), (0.1, L, False), (0.1, R, False)]
              + both(0.3)), 1)
g = gp.Gesture((L, R), 1)
check("both sticks once (presses 1): goes off", presses(g, both(0)), 1)
g = gp.Gesture(("right/b",), 2)
check("one button double-clicked: goes off",
      presses(g, [(0, "right/b", True), (0.1, "right/b", False), (0.3, "right/b", True)]), 1)
g = gp.Gesture(("right/b",), 2)
check("other buttons don't count", presses(g, [(0, "right/a", True), (0.2, "right/a", True)]), 0)

check("one controller: its stick alone", gp.one_controller((L, R), {"right"}), (R,))
check("one controller (left): its stick alone", gp.one_controller((L, R), {"left"}), (L,))
check("both controllers: the gesture as set", gp.one_controller((L, R), {"left", "right"}), None)
check("no controllers: nothing", gp.one_controller((L, R), set()), None)
check("two buttons on one controller: as set", gp.one_controller(("right/a", "right/b"), {"right"}), None)
check("one button: as set", gp.one_controller(("right/b",), {"right"}), None)
g = gp.Gesture(gp.one_controller((L, R), {"right"}), 2)
check("one controller: its stick clicked twice goes off",
      presses(g, [(0, R, True), (0.1, R, False), (0.3, R, True), (0.4, R, False)]), 1)
g = gp.Gesture(gp.one_controller((L, R), {"right"}), 2)
check("one controller: its stick clicked once, nothing", presses(g, [(0, R, True), (0.1, R, False)]), 0)

VR = ("left/thumbstick", "right/thumbstick", "right/b", "right/a")
check("no pause_gesture: both sticks twice", gp.gesture_of({}, VR), ((L, R), 2))
check("pause_gesture null: none", gp.gesture_of({"pause_gesture": None}, VR), None)
check("one button, presses 1: still twice", gp.gesture_of({"pause_gesture": {"buttons": ["right/b"], "presses": 1}}, VR),
      (("right/b",), 2))
check("unknown buttons dropped", gp.gesture_of({"pause_gesture": {"buttons": ["right/zz", "right/a"]}}, VR),
      (("right/a",), 2))
check("settings: defaults", gp.settings_of({}, VR)["auto"], True)
check("settings: unknown desktop mode is hide", gp.settings_of({"pause_desktop": "x"}, VR)["desktop"], "hide")


# ---------------------------------------------------------------- pausing by itself
class StubWorker:
    def __init__(self, log, save):
        self.jobs = []
        self.busy = False
        self.keep = ()

    def start(self):
        pass

    def submit(self, job, *args):
        self.jobs.append(job.__name__)

    def snapshot(self):
        return {"units": [], "remote": False, "desktop": None}

    def restore(self, stopped):
        self.restored = stopped

    def pause(self, desktop):
        pass

    def resume(self):
        pass

    def enforce(self):
        pass

    def defer_remote(self):
        pass


class StubWatch:
    connected = False

    def __init__(self, log):
        pass

    def start(self):
        pass

    def set_gesture(self, spec):
        self.spec = spec

    def set_touch_feed(self, on):
        self.touch = on

    def helper_started(self):
        pass


tmp = tempfile.mkdtemp(prefix="ft-pause-test-")
gp.STATE_PATH = os.path.join(tmp, "pause.json")
gp.SCREENS = f"\0ft_pause_test_{os.getpid()}_screens"
gp.HELPER = f"\0ft_pause_test_{os.getpid()}_helper"  # "paused 1|0" mustn't reach the live pointer helper
os.makedirs(os.path.join(tmp, "frametop-hands"))
gp.PARK_PATH = os.path.join(tmp, "frametop-hands", "park")
gp.CONTROLLERS_PATH = os.path.join(tmp, "frametop-hands", "controllers")
RealWorker = gp.Worker
gp.Worker, gp.ControllerWatch = StubWorker, StubWatch
changes = []


def new(rules=None):
    """A relay starting afresh: not paused before."""
    if os.path.exists(gp.STATE_PATH):
        os.remove(gp.STATE_PATH)
    changes.clear()
    p = gp.GamePause(lambda *a: None, changes.append, VR)
    p.configure(dict({"pause_sound": False}, **(rules or {})))
    return p


p = new()
p.game_state(True, 0)
check("a game starts: paused", (p.paused, p.reason, p.ends_with_game), (True, "game", True))
check("the relay heard", changes, [True])
with open(gp.STATE_PATH) as f:
    check("the state file: compact JSON, as before", json.loads(f.read())["paused"], True)
check("...written by a temp file of its own, none left", sorted(n for n in os.listdir(tmp) if "pause" in n), ["pause.json"])
p.game_state(True, 5)
p.tick(5)
check("the helper repeats it: still paused, nothing new", (p.paused, changes), (True, [True]))
p.game_state(False, 10)
p.tick(12)
check("the game ends: not yet resumed", p.paused, True)
p.tick(15.1)
check("5 s later: resumed", (p.paused, changes), (False, [True, False]))
check("the worker paused and resumed", p.worker.jobs, ["pause", "resume"])

p = new()
p.game_state(True, 0)
p.game_state(False, 10)
p.game_state(True, 12)
p.tick(16)
check("the next game starts within 5 s: stays paused", p.paused, True)
p.game_state(False, 20)
p.tick(25.1)
check("and resumes 5 s after that one ends", p.paused, False)

p = new()
p.game_state(True, 0)
p.worker.jobs.clear()
p.toggle("gesture", 1)
p.set(False, "command", 2)
check("no resuming during a game: still paused, nothing run", (p.paused, p.worker.jobs), (True, []))
p.game_state(False, 40)
p.tick(45.1)
check("it resumes as the game ends", p.paused, False)

p = new()
p.toggle("command", 0)
check("paused outside a game: not tied to one", (p.paused, p.ends_with_game), (True, False))
p.game_state(True, 1)
p.game_state(False, 10)
p.tick(20)
check("a game comes and goes: still paused", p.paused, True)
p.toggle("command", 21)
check("toggled: running", p.paused, False)

p = new({"pause_auto": False})
p.game_state(True, 0)
check("auto off: a game doesn't pause", p.paused, False)
p.toggle("gesture", 1)
p.toggle("gesture", 2)
check("auto off: a pause during a game can't be undone during it", p.paused, True)
p.game_state(False, 10)
p.tick(15.1)
check("auto off: a pause during a game ends with it", p.paused, False)

p = new()
p.game_state(True, 0)
p.tick(0 + gp.GAME_STALE + 0.1)
check("the helper goes quiet: the game counts as ended", p.game, False)
p.tick(0 + gp.GAME_STALE + gp.RESUME_DELAY + 0.2)
check("and the pause ends", p.paused, False)

p = new()
p.toggle("gesture", 0)
q = gp.GamePause(lambda *a: None, changes.append, VR)
check("a relay restarted while paused stays paused", (q.paused, q.reason), (True, "gesture"))
check("and stops the services again", q.worker.jobs, ["enforce"])
told = []
q.tell_screens = told.append
q.screens_seen(4242)
check("the desktop that reports in first hears the pause (2026-10-16: it showed, the pointer was off)",
      told, [True])
q.screens_seen(4242)
check("...once, not every second", told, [True])
q.screens_seen(None)
check("a sender without credentials changes nothing", told, [True])
q.screens_seen(4343)
check("a restarted desktop (new pid) hears it again", told, [True, True])
p.tell_screens = told.append
told.clear()
p.toggle("gesture", 1)
p.screens_seen(5151)
check("running: a new desktop hears nothing", told, [False])

# ---------------------------------------------------------------- a panel that floats in the game
def desktop_job(rules, floats, game=True):
    """What a pause asks the worker to do with the desktop."""
    p, asked = new(rules), []
    p.worker.submit = lambda job, *args: asked.extend(args)
    p.screens_seen(10)
    p.screens_float(floats)
    p.game_state(True, 0) if game else p.toggle("gesture", 0)
    return asked


check("close: a game closes the desktop", desktop_job({"pause_desktop": "close"}, False), ["close"])
check("...but hides it while a panel floats in games", desktop_job({"pause_desktop": "close"}, True), ["hide"])
check("...a pause you make outside a game still closes it", desktop_job({"pause_desktop": "close"}, True, game=False), ["close"])
check("hide stays hide", desktop_job({}, True), ["hide"])
p = new()
p.screens_seen(10)
p.screens_float(True)
p.screens_seen(11)
check("a new ft-screens says its own", p.floats, False)

# ---------------------------------------------------------------- hand tracking parked for games
parked = lambda: os.path.exists(gp.PARK_PATH)  # noqa: E731
p = new()
p.set_hands(True)
check("hand interaction on: the worker leaves hand tracking running", p.worker.keep, gp.HAND_UNITS)
check("not paused: not parked", parked(), False)
p.game_state(True, 0)
check("a game pauses Frametop: hand tracking parked", parked(), True)
p.dashboard_state(True)
check("the dashboard opens: unparked", parked(), False)
p.dashboard_state(False)
check("it closes: parked again", parked(), True)
p.toggle("gesture", 1)
check("no toggling Frametop back on during the game: still parked", parked(), True)
p.game_state(False, 10)
p.game_state(True, 20)
check("the next game: parked", parked(), True)
p.worker.jobs.clear()
p.set_hands(False)
check("hand interaction off mid-pause: the worker stops what the pause kept",
      (p.worker.keep, p.worker.jobs), ((), ["enforce"]))
check("...and the park stays, for ft-cutouts' tracker", parked(), True)
p.worker.jobs.clear()
p.set_hands(False)
check("off again: nothing more to stop", p.worker.jobs, [])
p.set_hands(True, always=True)
check("HANDS_MODE=always: the worker leaves hand tracking running", p.worker.keep, gp.HAND_UNITS)
check("and it isn't parked in the game", parked(), False)
p.set_hands(False, always=True)
check("always without hand interaction: still left running", (parked(), p.worker.keep), (False, gp.HAND_UNITS))
p.set_hands(True)
check("back to the other modes: parked again", parked(), True)
p.set_hands(False)
p.dashboard_state(True)
check("without hand interaction the dashboard unparks too", parked(), False)
p.dashboard_state(False)
p.game_state(False, 25)
p.tick(30.1)
check("a resume unparks without hand interaction", parked(), False)
p.set_hands(True)
p.game_state(False, 30)
gp.PARK_PATH = os.path.join(tmp, "not-yet", "frametop-hands", "park")
p.game_state(True, 40)
check("a pause before hand tracking ever ran makes its folder and parks",
      (parked(), oct(os.stat(os.path.dirname(gp.PARK_PATH)).st_mode & 0o777)), (True, "0o700"))
p.game_state(False, 50)
p.tick(55.1)
check("...and the resume unparks", parked(), False)
gp.PARK_PATH = os.path.join(tmp, "frametop-hands", "park")
p.set_hands(False)

# ---------------------------------------------------------------- hand controllers
# Always on with HANDS_CONTROLLERS (user, 2026-12-06): the driver connects the hands whenever hand
# tracking runs, and hand tracking runs through games with them on (a game's play space setup
# comes after it starts; user, 2026-12-06).
controllers = lambda: os.path.exists(gp.CONTROLLERS_PATH)  # noqa: E731
p = new()
p.set_hands(False, controllers=True)
check("hand controllers alone keep the hand units through a pause", p.worker.keep, gp.HAND_UNITS)
check("not paused: hand controllers on", controllers(), True)
with open(gp.CONTROLLERS_PATH) as f:
    check("...the file says why", "HANDS_CONTROLLERS" in f.read(), True)
p.toggle("gesture", 1)
check("a pause by hand: still on", controllers(), True)
p.toggle("gesture", 2)
p.set_hands(True, controllers=True)
p.game_state(True, 10)
check("a game pauses Frametop: still on, and hand tracking not parked", (controllers(), parked()), (True, False))
p.dashboard_state(True)
check("the dashboard opens: still unparked", (controllers(), parked()), (True, False))
p.dashboard_state(False)
p.set_hands(True, always=True, controllers=True)
check("HANDS_MODE=always: unparked in the game, the hands are its controllers", (controllers(), parked()), (True, False))
p.set_hands(True, controllers=False)
check("switched off mid-game: gone", (controllers(), parked()), (False, True))
p.set_hands(True, controllers=True)
check("on again: back", controllers(), True)
p.game_state(False, 20)
check("the game ends: still on", controllers(), True)
p.tick(20 + gp.RESUME_DELAY + 1)
r = gp.GamePause(lambda *a: None, changes.append, VR)
os.remove(gp.CONTROLLERS_PATH)
r.set_hands(False, controllers=True)
check("a relay restarted puts them back with its settings", controllers(), True)
r = gp.GamePause(lambda *a: None, changes.append, VR)
r.set_hands(False, controllers=False)
check("a relay started with them off clears one left over", controllers(), False)
gp.CONTROLLERS_PATH = os.path.join(tmp, "not-yet-c", "frametop-hands", "controllers")
r.set_hands(False, controllers=True)
check("turning them on makes the folder, owner only",
      (controllers(), oct(os.stat(os.path.dirname(gp.CONTROLLERS_PATH)).st_mode & 0o777)), (True, "0o700"))
gp.CONTROLLERS_PATH = os.path.join(tmp, "frametop-hands", "controllers")
r.set_hands(False)

q.toggle("gesture", 1)
r = gp.GamePause(lambda *a: None, changes.append, VR)
check("resumed: the next relay starts running", r.paused, False)

# ---------------------------------------------------------------- relay restarts
def restart_with(state):
    with open(gp.STATE_PATH, "w") as f:
        json.dump(state, f)
    return gp.GamePause(lambda *a: None, changes.append, VR)


r = restart_with({"paused": False, "stopped": {"units": ["frametop-gaze.service"], "remote": True, "desktop": None}})
check("restarted after a resume, before its job ran: the next relay resumes what the pause stopped",
      (r.paused, r.worker.jobs, r.worker.restored["units"]), (False, ["resume"], ["frametop-gaze.service"]))
r = restart_with({"paused": False, "stopped": {"units": [], "remote": False, "desktop": "closed"}})
check("...a closed desktop too", r.worker.jobs, ["resume"])
r = restart_with({"paused": False, "stopped": {"units": [], "remote": False, "desktop": "hidden"}})
check("...but nothing to start: nothing", r.worker.jobs, [])
r = restart_with({"paused": False, "stopped": "junk"})
check("...a broken list: nothing", (r.paused, r.worker.jobs), (False, []))

r = restart_with({"paused": True, "reason": "game", "ends_with_game": True, "stopped": {}})
check("restarted during a pause that ends with its game: the game counts as running",
      (r.paused, r.game, r.worker.jobs), (True, True, ["enforce"]))
now = time.monotonic()
r.game_state(False, now)
r.tick(now + gp.RESUME_DELAY + 0.1)
check("...the helper says it ended: resumed", r.paused, False)
r = restart_with({"paused": True, "reason": "game", "ends_with_game": True, "stopped": {}})
now = time.monotonic()
r.tick(now + gp.GAME_STALE + 0.1)
r.tick(now + gp.GAME_STALE + gp.RESUME_DELAY + 0.2)
check("...no word from the helper at all (SteamVR stopped too): resumed", r.paused, False)
r = restart_with({"paused": True, "reason": "gesture", "ends_with_game": False, "stopped": {}})
check("restarted during a pause not tied to a game: a game assumed, so no resuming during one",
      (r.paused, r.game, r.ends_with_game), (True, True, False))
now = time.monotonic()
r.resume("you", now)
check("...resuming waits for the helper's word", r.paused, True)
r.game_state(False, now)
r.tick(now + gp.RESUME_DELAY + 0.1)
check("...no game: the pause isn't the game's, so it holds", r.paused, True)
r.resume("you", now)
check("...and resumes when asked", r.paused, False)

# ---------------------------------------------------------------- desktop starts mid-pause
p = new()
told = []
p.tell_screens = told.append
p.screens_report(False)
check("running, ft-screens running: nothing said", told, [])
p.toggle("gesture", 0)
told.clear()
p.screens_report(True)
check("paused, ft-screens paused: nothing said", told, [])
p.screens_report(False)
check("paused, ft-screens missed it: told again", told, [True])
p.desktop_started()
check("a desktop starts mid-pause: hand tracking stops again", p.worker.jobs[-1], "enforce")
check("remote access waits for the resume", (p.defer_remote(), p.worker.jobs[-1]), (True, "defer_remote"))
p.toggle("gesture", 1)
told.clear()
p.screens_report(True)
check("resumed, ft-screens missed it: told again", told, [False])
n = len(p.worker.jobs)
p.desktop_started()
check("running: a desktop start changes nothing", (p.defer_remote(), len(p.worker.jobs)), (False, n))

# ---------------------------------------------------------------- the worker
calls = []
unit_state = {}


def fake_output(cmd, timeout=10):
    if cmd[:3] == ["systemctl", "--user", "is-active"]:
        return unit_state.get(cmd[3], "inactive") + "\n"
    return ""


def fake_run(cmd, timeout=30):
    calls.append(cmd)
    if cmd[:3] == ["pgrep", "-x", "ft-screens"]:
        return 0 if desktop_up else 1
    return 0


gp.output, gp.run = fake_output, fake_run
desktop_up = True
w = RealWorker(lambda *a: None, lambda: None)
unit_state = {"frametop-gaze.service": "activating", "frametop-hands.service": "active", "steamvr.service": "active"}
calls.clear()
w.stop_units()
check("a gaze service systemd is restarting counts as running: it stops", calls[0],
      ["systemctl", "--user", "stop", "frametop-gaze.service", "frametop-hands.service"])
check("failed and inactive units don't", (gp.active("x.service"), gp.active("frametop-camd.service")), (False, False))

w.restore({"units": ["frametop-gaze.service", "frametop-hands.service"]})
unit_state = {}
calls.clear()
w.resume()
check("resumed with SteamVR off: nothing starts", [c for c in calls if c[:3] == ["systemctl", "--user", "start"]], [])
check("...and the list is cleared", w.snapshot()["units"], [])

w.restore({"units": ["frametop-gaze.service", "frametop-hands.service"]})
unit_state = {"steamvr.service": "active"}
w.hands_with_desktop, desktop_up = True, False
calls.clear()
w.resume()
check("HANDS_MODE=frametop, no desktop: only gaze starts",
      [c for c in calls if c[:3] == ["systemctl", "--user", "start"]],
      [["systemctl", "--user", "start", "frametop-gaze.service"]])
w.restore({"units": ["frametop-gaze.service", "frametop-hands.service"]})
desktop_up = True
calls.clear()
w.resume()
check("...with the desktop: both", [c for c in calls if c[:3] == ["systemctl", "--user", "start"]],
      [["systemctl", "--user", "start", "frametop-gaze.service", "frametop-hands.service"]])
w.restore({"units": ["frametop-hands.service"]})
w.hands_with_desktop, desktop_up = False, False
calls.clear()
w.resume()
check("hand tracking started by hand (not HANDS_MODE=frametop): back without a desktop too",
      [c for c in calls if c[:3] == ["systemctl", "--user", "start"]],
      [["systemctl", "--user", "start", "frametop-hands.service"]])
w.defer_remote()
check("a deferred remote desktop is on the list", w.snapshot()["remote"], True)

# pause_desktop close: the next VR game starts before the resume brings the desktop back, so
# frametop-session.sh refuses to start it; it stays closed, so the next resume starts it
start_rc = 1
run_before = gp.run


def refusing_run(cmd, timeout=30):
    calls.append(cmd)
    if cmd == [gp.DESKTOPS, "start"]:
        return start_rc
    return run_before(cmd, timeout)


gp.run = refusing_run
w.restore({"desktop": "closed"})
desktop_up = False
calls.clear()
w.resume()
check("a closed desktop that doesn't start for another reason (no SteamVR): not tried again later",
      w.snapshot()["desktop"], None)
w.in_game = lambda: True
w.restore({"desktop": "closed"})
calls.clear()
w.resume()
check("a closed desktop that doesn't start (a game came first) stays closed", w.snapshot()["desktop"], "closed")
w.pause("close")
check("...the next game's pause finds no desktop: still closed", w.snapshot()["desktop"], "closed")
start_rc = 0
calls.clear()
w.resume()
check("...that game's resume starts it", ([gp.DESKTOPS, "start"] in calls, w.snapshot()["desktop"]), (True, None))
gp.run = run_before
w.in_game = lambda: False

# the relay tells its worker when a game runs (a refused start is kept closed then)
p = new()
check("no game: not kept", p.worker.in_game(), False)
p.game_state(True, 0)
check("a game runs: kept", p.worker.in_game(), True)

p = new({"pause_gesture": None})
check("pause_gesture null: the reader gets none", p.watch.spec, None)
check("status", sorted(p.status()), sorted(["t", "paused", "reason", "since", "ends_with_game", "game", "busy",
                                            "stopped", "gesture_reader", "auto", "desktop"]))

print("FAILED: " + ", ".join(failures) if failures else "all passed", flush=True)
shutil.rmtree(tmp)
sys.exit(1 if failures else 0)
