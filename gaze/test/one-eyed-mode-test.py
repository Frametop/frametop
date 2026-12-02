#!/usr/bin/env python3
"""Offline test of One-eyed mode (GAZE_ONE_EYE, gaze/oneeye.py) in the gaze service: the setting
and who wins against SteamVR's Track Dominant Eye Only, ft-gazed's live gaze with each tracker
(the other eye's reading never reaches the gaze, the lessons or the counts), what counts as
calibrated, the conflict the checks report, and the headset fit check's words.
one-eye-test.py covers SteamVR's own setting, and one-eyed-tracker-test.py our tracker.

ft-gazed's Service is built without its sockets, and the checks with a stand-in service, so
nothing reaches the live gaze service.

  gaze/test/one-eyed-mode-test.py
"""
import importlib.machinery
import importlib.util
import os
import sys
import tempfile
import types
from collections import deque

HOME = tempfile.mkdtemp(prefix="ft-one-eyed-mode-test-")
os.environ["HOME"] = HOME  # before gazecal: its STATE follows HOME

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, ".."))
import gazecheck  # noqa: E402
import oneeye  # noqa: E402
from fitcheck import FitCheck  # noqa: E402
from gazecal import Correction, EyeFallback, EyeWeights, GazeLock  # noqa: E402

loader = importlib.machinery.SourceFileLoader("ftgazed", os.path.join(HERE, "..", "ft-gazed"))
gazed = importlib.util.module_from_spec(importlib.util.spec_from_loader("ftgazed", loader))
loader.exec_module(gazed)
logs = []
gazed.log = lambda msg: logs.append(msg)

failures = []


def check(what, got, want):
    ok = got == want
    print(f"{'ok  ' if ok else 'FAIL'}  {what}" + ("" if ok else f": got {got!r}, want {want!r}"), flush=True)
    if not ok:
        failures.append(what)


# --- The setting, and who wins ---
check("no setting: off", oneeye.setting({}), "off")
check("left", oneeye.setting({"GAZE_ONE_EYE": "left"}), "left")
check("right", oneeye.setting({"GAZE_ONE_EYE": "right"}), "right")
check("anything else: off", [oneeye.setting({"GAZE_ONE_EYE": v}) for v in ("Left", "both", "1", "")], ["off"] * 4)
check("off, SteamVR tracks both: both eyes", oneeye.choose("off", None), (None, None))
check("off, SteamVR tracks the right alone: that eye, by SteamVR", oneeye.choose("off", 1), (1, "steamvr"))
check("left: the left eye, by Frametop", oneeye.choose("left", None), (0, "frametop"))
check("left wins over SteamVR's right", oneeye.choose("left", 1), (0, "frametop"))
check("...and that is a conflict", oneeye.conflict(0, "frametop", 1), True)
check("the two naming the same eye: none", oneeye.conflict(0, "frametop", 0), False)
check("SteamVR's setting alone: none", oneeye.conflict(1, "steamvr", 1), False)
check("One-eyed mode leaves the other eye out with SteamVR's tracker", oneeye.left_out(0, "frametop", False), 1)
check("...and with ours", oneeye.left_out(0, "frametop", True), 1)
check("SteamVR's setting leaves it out of its own tracker", oneeye.left_out(1, "steamvr", False), 0)
check("...but ours still sees both", oneeye.left_out(1, "steamvr", True), None)
check("both eyes: none left out", oneeye.left_out(None, None, False), None)


# --- ft-gazed's live gaze: the parts of Service the samples go through, no sockets ---
def service(setting, steamvr=None, tracker="steam"):
    svc = gazed.Service.__new__(gazed.Service)
    svc.override, svc.tracker, svc.source = None, tracker, "mmap1"
    svc.one_eye_set, svc.tracked = setting, lambda: steamvr
    svc.one_eye, svc.one_eye_by = None, None
    svc.models = {name: Correction() for name in gazed.SOURCES}
    svc.counts = dict.fromkeys(("samples", "sent", "blinks", "one_eye", "one_eye_used", "lost_left", "lost_right",
                                "looking_down", "dropped"), 0)
    svc.opens, svc.vergence = (deque(maxlen=90), deque(maxlen=90)), deque(maxlen=90)
    svc.lost, svc.bad_at, svc.fallback = [False, False], [0.0, 0.0], EyeFallback()
    svc.last_sample, svc.low_until = 0.0, [0.0, 0.0]
    svc.fix = GazeLock(radius=1.0)
    svc.bridge = gazed.EyeBridge()
    svc.weights = {"steam": EyeWeights(), "own": EyeWeights()}
    svc.correction = lambda name, hy, hp: (0.0, 0.0)
    svc.sent, svc.seen = [], []
    svc.send = lambda t, hy, hp, rhy, rhp, eyes: (svc.sent.append((round(hy, 2), round(hp, 2))), svc.seen.append(eyes))
    svc.note_one_eye()
    return svc


def feed(svc, n=90, unc=(0.001, 0.001), opens=(0.8, 0.8), left=(-9.0, 7.0), right=(5.0, 2.0)):
    """SteamVR's tracker: each eye's own reading. The left looks somewhere else altogether, as a
    blind or prosthetic eye does."""
    for i in range(n):
        src = {"mmap1": {"hy": -2.0, "hp": 4.5, "unc": list(unc), "open": list(opens)}}
        if left:
            src["left"] = {"hy": left[0], "hp": left[1]}
        if right:
            src["right"] = {"hy": right[0], "hp": right[1]}
        svc.on_eyes_sample({"t": i / 90, "src": src}, False)


svc = service("off")
check("off: both eyes", (svc.one_eye, svc.one_eye_by, svc.sides), (None, None, ("left", "right")))
feed(svc)
check("off: the gaze is the two eyes' mean", svc.sent[-1], (-2.0, 4.5))

logs.clear()
svc = service("right")
check("right: the right eye, by Frametop", (svc.one_eye, svc.one_eye_by, svc.sides), (1, "frametop", ("right",)))
check("...said in the log", logs, ["One-eyed mode: the gaze is your right eye's alone"])
check("...its own source before any calibration (the combined gaze has the other eye in it)", svc.kind, "eyes")
feed(svc)
check("right: the gaze is the right eye's alone", (len(svc.sent), set(svc.sent)), (90, {(5.0, 2.0)}))
check("...the left eye's reading isn't kept for the lessons", {tuple(e) for e in svc.seen}, {(None, (5.0, 2.0))})
check("...not counted as an eye dropping out, or as lost", (svc.counts["one_eye"], svc.counts["lost_left"]), (0, 0))

svc = service("right")
feed(svc, unc=(0.02, 0.001), opens=(0.0, 0.8))
check("right, the left eye closed or lost: no change", (len(svc.sent), svc.counts["blinks"], svc.counts["lost_left"]),
      (90, 0, 0))
svc = service("right")
feed(svc, opens=(0.8, 0.0))
check("right, the right eye closed: nothing goes out, however well the left is seen",
      (svc.sent, svc.counts["blinks"]), ([], 90))
svc = service("right")
feed(svc, unc=(0.001, 0.02))
check("right, the right eye lost: nothing goes out", (svc.sent, svc.counts["lost_right"]), ([], 90))
svc = service("right")
feed(svc, right=None)
check("right, no reading for it: nothing goes out", svc.sent, [])
svc = service("left")
feed(svc)
check("left: the gaze is the left eye's alone", set(svc.sent), {(-9.0, 7.0)})

# The setting changing while it runs (load_settings calls note_one_eye), and SteamVR's.
svc = service("off", steamvr=1)
check("off, SteamVR tracks the right alone: followed", (svc.one_eye, svc.one_eye_by), (1, "steamvr"))
check("...the combined gaze until that eye is calibrated", svc.kind, "source")
svc.one_eye_set = "left"
logs.clear()
svc.note_one_eye()
check("turned on for the left: Frametop's eye wins", (svc.one_eye, svc.one_eye_by, svc.steam_one), (0, "frametop", 1))
check("...said in the log", logs, ["One-eyed mode: the gaze is your left eye's alone"])
svc.one_eye_set = "off"
svc.tracked = lambda: None
logs.clear()
svc.note_one_eye()
check("both off again", (svc.one_eye, svc.one_eye_by, logs), (None, None, ["both eyes again"]))


# Our own tracker in the mode sends the one eye only (ft-eyes reads no other camera).
def feed_own(svc, eyes, opens=(0.8, 0.8), n=90):
    for i in range(n):
        g = next((e for e in eyes if e), (0.0, 0.0))
        svc.on_eyes_sample({"t": i / 90, "src": {
            "mmap1": {"unc": [0.001, 0.001], "open": list(opens)},
            "own": {"hy": g[0], "hp": g[1], "eyes": [list(e) if e else None for e in eyes]}}}, True)


svc = service("left", tracker="own")
check("our tracker, left: our tracker's gaze", svc.kind, "own")
feed_own(svc, [(4.0, 2.0), None])
check("our tracker, left: its gaze goes out", (len(svc.sent), svc.sent[-1]), (90, (4.0, 2.0)))
check("...not counted as an eye dropping out", (svc.counts["one_eye"], svc.counts["blinks"]), (0, 0))
svc = service("left", tracker="own")
feed_own(svc, [(4.0, 2.0), (6.0, 2.0)])   # an ft-eyes not restarted yet still sends both
check("our tracker, left, an old ft-eyes sending both: the right is dropped here", set(svc.sent), {(4.0, 2.0)})
svc = service("left", tracker="own")
feed_own(svc, [(4.0, 2.0), None], opens=(0.8, 0.0))
check("our tracker, left: the right eye's lid closing is no blink", (len(svc.sent), svc.counts["blinks"]), (90, 0))
svc = service("left", tracker="own")
feed_own(svc, [(4.0, 2.0), None], opens=(0.0, 0.8))
check("our tracker, left: its own blink drops the gaze", (svc.sent, svc.counts["blinks"]), ([], 90))


# --- The checks: calibrated, and the conflict ---
def checks(svc, gaze_on=True):
    c = gazecheck.Checks.__new__(gazecheck.Checks)
    c.svc, c.gaze_on = svc, gaze_on
    return c


svc = service("right")
svc.mmap_unknown = False
c = checks(svc)
check("right, not calibrated", c.calibrated(), False)
svc.models["right"].samples = 9
check("right, the right eye calibrated: calibrated (the left never will be)", c.calibrated(), True)
svc.one_eye_set = "off"
svc.note_one_eye()
check("off again: the left needs a calibration too", (svc.kind, c.calibrated()), ("source", False))

svc = service("left", steamvr=1)
c = checks(svc)
check("One-eyed mode left, SteamVR tracks the right alone: the problem says so", c.problem(),
      "One-eyed mode goes by your left eye, but SteamVR tracks only your right (Track Dominant Eye Only in "
      "SteamVR's settings). Turn that off, or set its dominant eye to the left")
check("...not with the gaze pointer off", checks(svc, gaze_on=False).problem(), None)
svc = types.SimpleNamespace(one_eye=0, one_eye_by="frametop", steam_one=0)
check("the two naming the same eye: no conflict", oneeye.conflict(svc.one_eye, svc.one_eye_by, svc.steam_one), False)

# --- The headset fit check ---
fit = FitCheck(ignore=0, one_eyed=True)
for i in range(400):
    fit.feed({"src": {"mmap1": {"hy": 0.0, "hp": 0.0, "unc": [0.02, 0.001], "open": [0.0, 0.8]}}}, i / 90)
check("fit: the left-out eye's card", fit.status(0)[0], "not used")
check("fit: the tracked eye's card", fit.status(1)[0], "tracking")
hints = fit.hints()
check("fit: says which eye counts", hints[0], "One-eyed mode: only your right eye counts here.")
check("fit: no losses blamed on the left-out eye", any("Left eye: lost" in h for h in hints), False)
check("fit: the tracked eye is fine", hints[-1], "Your right eye is tracked everywhere you've looked so far.")

print("FAILED: " + ", ".join(failures) if failures else "all passed")
sys.exit(1 if failures else 0)
