#!/usr/bin/env python3
"""Offline test of One-eyed mode (GAZE_ONE_EYE, gaze/oneeye.py) in our tracker: ft-eyes reads the
setting by the eye's name (its cameras are numbered the other way round from ft-gazed's eyes), a
calibration made with both eyes maps the one eye alone while the mode is on (the file keeps
both), one that never mapped it counts as none, a calibration made in the mode takes each dot
with that eye alone whatever the other does, a click teaches only it, and the status and the
fit coach's reading name only it. one-eyed-mode-test.py covers the gaze service.

Pupil positions are written into ft-eyes' eye histories as its frames would leave them: no
cameras, SteamVR or live gaze service. Needs the tracker's Python (numpy, OpenCV).

  scripts/in-box /opt/frametop/venv/bin/python gaze/test/one-eyed-tracker-test.py
"""
import importlib.machinery
import importlib.util
import json
import math
import os
import shutil
import sys
import tempfile
from pathlib import Path

HOME = tempfile.mkdtemp(prefix="ft-eyes-one-eyed-test-")
os.environ.update(HOME=HOME, FT_EYES_CAMS="/nonexistent", FT_EYES_STATE=os.path.join(HOME, "eyes"),
                  FT_EYES_MODEL="classic")
os.environ.pop("FT_EYES_ONE_EYE", None)
GAZE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(GAZE))
sys.path.insert(0, str(GAZE / "tracker"))

import gazecheck  # noqa: E402

loader = importlib.machinery.SourceFileLoader("fteyes", str(GAZE / "tracker" / "ft-eyes"))
fe = importlib.util.module_from_spec(importlib.util.spec_from_loader(loader.name, loader))
loader.exec_module(fe)

failures = []
RIGHT, LEFT = 0, 1   # ft-eyes' cameras


def check(what, got, want):
    ok = got == want
    print(f"{'ok  ' if ok else 'FAIL'}  {what}" + ("" if ok else f": got {got!r}, want {want!r}"), flush=True)
    if not ok:
        failures.append(what)


DOTS = [d[:2] for d in gazecheck.check_dots("full", True)]   # 27 dots, out to +-30 across
CENTRE = {RIGHT: (300.0, 200.0), LEFT: (330.0, 205.0)}        # the pupil looking ahead


def pupil(eye, yaw, pitch):
    """Where an eye's pupil sits for a gaze: 4 px a degree, yaw +left moves it to lower x."""
    x0, y0 = CENTRE[eye]
    return x0 - 4.0 * yaw + 0.02 * yaw * pitch, y0 - 4.0 * pitch


class Clock:
    t = 100.0


def look(tracker, yaw, pitch, seen=(RIGHT, LEFT), still=(), jitter=(), command="calib-point"):
    """Half a second at a dot: 45 frames per eye that's seen (still: those that don't follow the
    look, as a blind or prosthetic eye; jitter: those that jump about), then calib-point over
    that window, or a click at its end."""
    t0 = Clock.t
    for i in range(45):
        t = t0 + i / 90
        for e in tracker.eyes:
            if e.eye not in seen:
                continue
            x, y = CENTRE[e.eye] if e.eye in still else pupil(e.eye, yaw, pitch)
            if e.eye in jitter:
                x += 0.5 * (i - 22)
            e.history.append((t, x, y, math.nan, math.nan))
    Clock.t = t0 + 1.0
    if command == "click":
        return tracker.command(f"click {t0 + 0.5:.6f} {yaw:.4f} {pitch:.4f}")
    return tracker.command(f"calib-point {t0:.6f} {t0 + 0.5:.6f} {yaw:.4f} {pitch:.4f}")


# --- The setting: by name, since camera 0 here is the right eye ---
check("no setting: both eyes", (fe.ONE_EYE, fe.one_eye_setting()), (None, None))
conf = Path(HOME, ".config", "frametop.conf")
conf.parent.mkdir(parents=True)
conf.write_text("GAZE_ONE_EYE=left\n")
check("GAZE_ONE_EYE=left: the left camera (1 here)", fe.one_eye_setting(), LEFT)
conf.write_text("GAZE_ONE_EYE=right\n")
check("GAZE_ONE_EYE=right: the right camera (0 here)", fe.one_eye_setting(), RIGHT)
os.environ["FT_EYES_ONE_EYE"] = "left"
check("FT_EYES_ONE_EYE wins", fe.one_eye_setting(), LEFT)
os.environ["FT_EYES_ONE_EYE"] = "off"
check("...also to turn it off", fe.one_eye_setting(), None)
del os.environ["FT_EYES_ONE_EYE"]
conf.write_text("GAZE_ONE_EYE=off\n")
check("off: both eyes", fe.one_eye_setting(), None)

# --- A calibration made with both eyes, then the mode turned on ---
tracker = fe.Tracker()
tracker.command("calib-start")
for yaw, pitch in DOTS:
    look(tracker, yaw, pitch)
check("both eyes: calibrated", tracker.command("calib-fit").startswith("ok 27 dots"), True)
check("...both mapped", (tracker.status()["mapped"], tracker.status()["one_eye"]), (["right", "left"], None))

fe.ONE_EYE = LEFT
tracker = fe.Tracker()
right, left = tracker.eyes
check("left only: the left eye mapped alone", (tracker.status()["mapped"], tracker.status()["one_eye"]),
      (["left"], "left"))
check("...the right eye gives no gaze and has no slip", (right.cal, right.filter, left.cal is not None), (None, None, True))
g = tracker.cal.gaze(LEFT, *pupil(LEFT, -12.0, 6.0))
check("...the left eye's mapping is the one it had", (round(g[0], 1), round(g[1], 1)), (-12.0, 6.0))
check("...the file keeps both eyes, for when the mode goes off", fe.eyes_model.Calibration.load(fe.CALIBRATION).eyes(),
      [RIGHT, LEFT])
r = look(tracker, 5.0, 0.0, command="click").split()
check("a click teaches the left eye only", (r[0], r[1:3], "nan" in r[3:5]), ("ok", ["nan", "nan"], False))
check("the fit coach's reading names the left camera only", list(json.loads(tracker.command("fit"))), [str(LEFT)])

# --- A calibration made in the mode: each dot is the left eye's alone ---
check("calib-start", tracker.command("calib-start"), "ok")
r = look(tracker, 0.0, 0.0, still=(RIGHT,))
check("the other eye still: taken with the left", r.split()[:3], ["ok", "0", "45"])
check("...the dot holds the left eye alone", sorted(tracker.dots[-1]["eye"]), [LEFT])
n = len(tracker.dots)
r = look(tracker, 10.0, 0.0, jitter=(RIGHT,))
check("the other eye jumping about: no matter", (r.split()[:3], sorted(tracker.dots[-1]["eye"])), (["ok", "0", "45"], [LEFT]))
r = look(tracker, 10.0, 5.0, seen=(RIGHT,))
check("the left eye not seen: not taken, however well the right is", r, "fail the left eye was seen in only 0 frames")
r = look(tracker, 10.0, 5.0, jitter=(LEFT,))
check("the left eye moved: not taken", r, "fail the left eye moved (5.5 px)")
check("...neither kept", len(tracker.dots), n + 1)

tracker.command("calib-start")
for yaw, pitch in DOTS[:8]:
    look(tracker, yaw, pitch, still=(RIGHT,))
check("too few dots: no calibration (every dot kept is the left eye's)", tracker.command("calib-fit"),
      "fail only 8 dots (need 12)")
tracker.command("calib-start")
for yaw, pitch in DOTS:
    look(tracker, yaw, pitch, still=(RIGHT,))
r = tracker.command("calib-fit")
check("all 27 dots: fitted on the left eye", r.startswith("ok 27 dots, fit median 0.0"), True)
check("...and says the right isn't used", "right not used (One-eyed mode)" in r and "left 0.0" in r, True)
check("...the left mapped only", (tracker.status()["mapped"], tracker.cal.info["eye_dots"]),
      (["left"], {"right": 0, "left": 27}))
g = tracker.cal.gaze(LEFT, *pupil(LEFT, 20.0, -8.0))
check("...on the dots", (round(g[0], 1), round(g[1], 1)), (20.0, -8.0))
rows = [json.loads(x) for x in open(fe.CALIBRATION.with_name("calibration-dots.jsonl"))]
check("...its dots in calibration-dots.jsonl have no right eye", {tuple(x["eye"]) for x in rows[-27:]}, {(str(LEFT),)})

# --- The mode switched to the eye that calibration never mapped ---
fe.ONE_EYE = RIGHT
tracker = fe.Tracker()
check("right only, a calibration of the left alone: not calibrated", (tracker.cal, tracker.status()["mapped"]),
      (None, None))
check("...neither eye gives a gaze", [e.cal for e in tracker.eyes], [None, None])

# --- The mode off again: that calibration's left eye carries on alone until the next one ---
fe.ONE_EYE = None
tracker = fe.Tracker()
check("off again: the left eye's calibration still works", tracker.status()["mapped"], ["left"])

shutil.rmtree(HOME, ignore_errors=True)
print("FAILED: " + ", ".join(failures) if failures else "all passed", flush=True)
sys.exit(1 if failures else 0)
