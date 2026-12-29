"""gazecheck: the gaze service's checks and calibration, in the panel fixed to the headset
(gaze/panel/ft-gazepanel; ft-gazed runs it). Every kind is made of dots shown at head-relative
directions: look at each one.

  quick   one dot in the middle of your view. It opens when the headset goes on: eyes seen
          for DON_DELAY after none for AWAY_MIN (SteamVR's tracker's variance for an eye under
          EYE_LOST). SteamVR's "HMD on" can't say: it repeats every minute or so, and it can
          stay on for hours with nobody in the headset. It also opens when our own tracker asks
          for a click (its "reseat": the headset may sit differently on your face now), at most
          once every QUICK_COOLDOWN, and on "quickcal" (Frametop Settings, or a mouse
          button or key combination mapped to Gaze quick check), and when a click's correction
          was past POINTER_GAZE_NUDGE_MAX (55 degrees; the helper's "recheck"): the tracker is
          far off. Ignored, it closes after QUICK_TIMEOUT and changes nothing. The headset going
          on is seen only while the gaze service is awake (gaze mode on, someone wearing it: see
          ft-gazed), so it also opens when gaze mode comes on after the service idled.
  five    the middle and four around it, when the first FIVE_COUNT lessons after a quick check
          were all over FIVE_LIMIT degrees off: the quick check didn't fix it. Its panel is
          wider than quick's, to hold them (PANEL_DEG).
  full    the calibration, as the gaze probe's: three rounds, dark, medium and bright (pupil
          size, and the tracker's error with it, changes with brightness), each the middle and
          a ring of six (SteamVR's tracker, RING degrees out) or eight (ours, whose fit goes wrong
          past its dots: OWN_RING, an oval 30 degrees out across and 18 up and down, near where the
          panel ends, since that's where its clicks miss most), half that in the middle round,
          turned 20 degrees a round. It opens
          whenever gaze mode is on without a calibration for the tracker in use and someone's
          in the headset, and on "calibrate". One that closes unfinished (ignored, too few
          dots) opens again only once the headset comes off and on, or gaze mode off and on.
          Frametop's screens hide while it runs (SCREENS_HIDDEN marks it, so an ft-gazed that
          died meanwhile has the next one show them again). Quitting it while there's still no
          calibration turns gaze mode off (POINTER_GAZE=0); turning it on again reopens it.
          Why gaze mode can't work yet goes in the status ("problem"), for Input Settings.

  fit     the headset fit check (on "fitcheck", Check headset fit on the Eye tracking page): live, a
          card per eye (tracked or lost, the tracker's signal, how much of the last 10 s it was
          seen) and hints, from the gaze probe's Headset fit (gaze/fitcheck.py), while you
          adjust the headset. A left click, Enter, a pinch, Meta+J or a press of the headset button runs its guided check (dots, then looks
          down, up, left and right); a right click, Meta+K or three presses of the headset button closes it, as
          does FIT_TIMEOUT.
          With our tracker installed, its first hint line is the fit coach's (gaze/fitcoach.py):
          where the headset sits, from where ft-eyes sees each pupil and glint (ft-eyes "fit",
          run for the check whichever tracker is in use). It's judged only while you look
          straight ahead (COACH_CENTRE), since the pupils move with the gaze. A good reading
          (the coach's "ok") is kept as your saved fit when the check closes (fitcoach.BASELINE,
          with SteamVR's IPD setting from the panel): the put-on check compares with it.

The fit watch (GAZE_FIT_WATCH=1 in frametop.conf, off by default until it's been tried; read
again when the file changes) adds two things, with our tracker installed, its reference
(gaze/fit-reference.json) and a saved fit (a full calibration of our tracker saves one):
  put-on  the quick check that opens when the headset goes on first reads the fit coach while
          you look at its dot, against your saved fit, and holds the dot meanwhile (at most
          PUTON_READ). If the headset sits more than fitcoach.MOVED_DEG from it, or the IPD
          setting changed, the panel widens (five's size) and says which way to move it, live,
          until it's back; then the dot is taken as usual. A left click, Enter, a pinch or Meta+J takes it as
          it sits, and after PUTON_TIMEOUT it's taken anyway. So the click teaches our tracker
          the headset where you meant it to be, not where it landed.
          With our tracker in use there's no quick check when the headset goes on (or when
          ft-eyes reseats): its slip filter and your clicks keep the gaze right as it sits. The
          put-on pill (gaze/putonpill.py) reads the same fit coach instead, while you look
          straight ahead, and says which way to move the headset until it's back, or "Looks
          good". GAZE_PUTON_QUICK=1 in frametop.conf brings the quick check back.
  pill    while gaze mode is on with our tracker and no check runs, a small pill low in view
          (the panel's "pill"; gaze/fitpill.py decides what it says) says which way to nudge
          the headset once it has sat more than fitpill.SHOW_DEG off the seating our tracker was
          calibrated at for fitpill.SHOW_HOLD, follows you as you move it, then says "Looks
          good" and goes. It reads ft-eyes' slip filter (each eye's "slip_deg" in its status,
          gaze/tracker/slipfilter.py), the one estimate the tracker corrects its gaze by, once
          that's sure to PILL_SD (PILL_FOLLOW_SD while it shows); ft-gazed's steady SteamVR
          looks and the glints keep it current (steamlook.py).
          While the pill is open, ft-eyes hears the headset is being moved ("adjusting"), and is
          asked for its status every PILL_EVERY.

A check asked for while the gaze service idles (quickcal, calibrate, fitcheck) wakes it and
waits until the tracker sends, at most ft-gazed's WAKE_SETTLE; then it opens, or logs why not.

The quick check's dot captures itself: from CHECK_SETTLE after it shows (the eyes getting
there), once the gaze has held within CHECK_SPREAD for CHECK_WINDOW (the probe's max spread and
capture time). It's the gaze holding still that counts, not where the tracker puts it, so it
works however far off the tracker is; a left click, Enter, an index pinch with hand tracking,
or Meta+J (the pointer helper's "calaccept") takes it now. The full calibration's and five's dots wait for that click: you
click when you're looking at the dot (the user asked for that: a steady gaze isn't always on
the dot), and the gaze held still up to then is taken (ACCEPT_SPREAD). They wait as long as
it takes, up to CLICK_IDLE. A dot not taken says why in the panel's note line (reject_reason:
gazecal.steady_samples' drop counts for SteamVR's tracker, ft-eyes' reply for ours), as does a
click with nothing taken after ACCEPT_WAIT, and a failed calibration names its most common
reason there and in the status. A right click or Meta+K ("calquit") closes the panel. The headset's own button on its right side
does both for controllers only (gaze/tripletap.py): one press clicks, three quick presses close it. A press
mapped to gaze precision or gaze drag counts as the left click (pointer/helper/calpanel.h);
Enter is the input relay's ("calkey 1" to the helper while the panel is up), and a pinch the
helper's own, read from ft-hands whether or not hand interaction is on. The
pointer hides meanwhile ("calpanel 1", renewed every second; the helper shows it again by itself
when that stops).

Our tracker's first calibration: before it has one, ft-eyes publishes no gaze (it maps pupils
to a gaze only with a calibration), so there's no gaze to hold still. Its calibration runs
anyway ("blind"): someone in the headset (SteamVR's tracker sees an eye) and ft-eyes answering
are enough to start it, each dot stands in for the gaze, and a click takes the CHECK_WINDOW up
to it. ft-eyes then checks that the pupils were seen and held still in that window (calib-point:
one eye is enough, and the dot is kept for that eye) and says why not. Without this, a fresh
install could never calibrate our tracker. A full calibration goes blind the same way whenever
ours sends no gaze for OWN_GONE: its calibration maps one eye, and that's the one you can't
show it now. Live 2026-10-18 a calibration with the left eye closed mapped only the right, and
the next one, with the right eye closed, took no dot: every click waited for a gaze that
couldn't come ("Waiting: the eye tracker isn't sending a gaze").

Looked away (our tracker's full calibration): where SteamVR saw both eyes at a dot, their mean more
than LOOKED_AWAY from it, past their usual offset in this calibration (the median over the dots
it took, from AWAY_OFFSET_MIN of them), and the dot isn't taken: "you looked away from the dot"
(looked_away; ft-eyes isn't asked). Live 2026-10-18 the palm menu opened the Steam menu
mid-calibration, and three dots were taken 17-35 degrees from where the user looked. A third
dot in a row like that is SteamVR being off, not you: it's taken, and the check stops for that
calibration (AWAY_GIVE_UP).

The service doesn't wait for ft-eyes' answers to calib-point and calib-fit (ask_eyes): the dot
shows its ring full, and further clicks do nothing until the answer comes, or its deadline
passes; while it fits, a right click doesn't close the panel either. Until 2026-10-09 it waited, up to 3 s a dot and 10 s for the fit, so the gaze stopped,
the helper's panel lease ran out (the pointer came back, and a click went to the desktop
behind the panel), and an answer over EYES_GONE closed the calibration as the headset coming off.

What a capture teaches:
  our tracker   quick and five: a click ("click T YAW PITCH", like a pointer lesson); full:
                calib-start, a calib-point for each dot, calib-fit (its calibration); and
                SteamVR's two eyes at each dot ft-eyes took, where SteamVR saw both: after the
                fit, SteamVR's affine for ft-gazed's fusion (gazecal.Fusion) is fitted on
                them and saved to fusion.json (kept as it was with under Fusion.MIN of them)
  SteamVR's     quick and five: a lesson for each eye, like the pointer's; full: each source's
                calibration fitted from the dots (gazecal.Correction, the probe's way), saved
                to calibration.json, and the lessons start over on top of it
Either way, how far off each eye was goes to the eye bias, and each capture to the lesson log.
"""

import json
import math
import os
import selectors
import signal
import socket
import statistics
import subprocess
import sys
import time
from collections import deque
from pathlib import Path

import fitcoach
import fitpill
import oneeye
import putonpill
import tripletap
from fitcheck import MIN_REGION, FitCheck, wrap
from gazecal import DEFAULT_MODEL, EYE_LOST, FUSION, STATE, Fusion, save_calibration, steady_samples

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "conf"))
import ft_conf  # noqa: E402  (frametop.conf's grammar, docs/config.md)
import ftipc  # noqa: E402  (questions to the datagram sockets)
import ft_store  # noqa: E402  (JSON files read and written safely)
PANEL_PROG = REPO / "gaze" / "build" / "ft-gazepanel"
PANEL = "\0ft_gazepanel"
POINTER = "\0ft_pointer_helper"
SCREENS = "\0ft_screens"
EYES = "\0ft_eyes"
CONF = Path.home() / ".config" / "frametop.conf"
CALIBRATION = STATE / "calibration.json"
POINTS = STATE / "points.jsonl"   # the probe's record of calibration dots, for its refine
CHECK_LOG = STATE / "checks.jsonl"
# A full calibration hid Frametop's screens and hasn't shown them again: close() takes it away.
# One left by an ft-gazed that died has the next one show them.
SCREENS_HIDDEN = STATE / "screens-hidden"

CHECK_SETTLE = 0.45
CHECK_WINDOW = 0.6
CHECK_SPREAD = 1.0     # degrees
ACCEPT_SPREAD = 2.5    # degrees: a capture asked for (calaccept) takes this much
CLICK_IDLE = 120.0     # seconds a dot of five or full waits for its click; then the check closes
LOOKED_AWAY = 15.0     # degrees: SteamVR's eyes this far from a full calibration's dot (our tracker's), past
                       # their usual offset in it, and the dot isn't taken: you looked away
AWAY_OFFSET_MIN = 3    # dots taken with SteamVR's eyes before their median offset counts
AWAY_GIVE_UP = 2       # dots in a row turned down as looked away: at a third, SteamVR is off, not you;
                       # that one's taken and the check stops
QUICK_TIMEOUT = 6.0
QUICK_COOLDOWN = 120.0
DON_DELAY = 3.0        # seconds of eyes after AWAY_MIN without: the headset went on
AWAY_MIN = 3.0
EYES_GONE = 2.0        # seconds without eyes that close a check: the headset came off
FIVE_LIMIT = 2.0
FIVE_COUNT = 3
DONE_PAUSE = 0.35      # seconds the filled dot shows before the next
RING = 20.0
OWN_RING = (30.0, 18.0)   # yaw, pitch: our tracker's ring (was 20 x 18 until 2026-11-22: clicks
                          # past 30 degrees missed by 4.7 median, its fit guessing out there)
ROUND_BG = (0.03, 0.33, 0.8)
ROUND_NAMES = ("dark", "medium", "bright")
RING_SCALE = (1.0, 0.5, 1.0)
PANEL_RETRY = 10.0
FULL_RETRY = 10.0      # seconds before an automatic calibration that failed to start tries again
FIT_TIMEOUT = 300.0    # seconds the fit check stays up
FIT_EVERY = 0.5        # seconds between its cards' updates (each is a new picture for the panel)
STUCK = "Aux button (right side of the headset): press once to click · stuck? Triple-tap it to close"
FIT_HINT_WIDTH = 95    # characters a hint line holds in the panel
COACH_CENTRE = 8.0     # degrees: the fit coach judges only while the gaze stays this near straight ahead
COACH_LEASE = 5.0      # seconds of ft-eyes asked for at a time, while the fit check is up
PUTON_REASON = "the headset went on"
PUTON_READ = 4.0       # seconds the put-on check holds the dot for a straight-ahead reading
PUTON_TIMEOUT = 30.0   # seconds it says what to move before the dot is taken as it sits
PUTON_GONE = 5.0       # seconds without eyes that close it meanwhile (adjusting loses them)
PILL_EVERY = 0.4       # seconds between the fit pill's readings (ft-eyes' status)
PILL_SD = 2.5          # degrees: an eye's slip counts for the pill once its filter is this sure
PILL_FOLLOW_SD = 4.5   # ...and while it shows: the lease's fast slip keeps slip_sd near 2.5-3, and
                       # up to 4 on glints alone (no SteamVR looks: the pill sits past RAW_DEG);
                       # with no readings at all it climbs past this within seconds
PILL_ADJUST = 2.0      # seconds of "adjusting" told ft-eyes at a time while the pill is open


def log(msg):
    print(f"ft-gazed: {msg}", file=sys.stderr, flush=True)


def check_dots(kind, own):
    """(yaw, pitch, round): head-relative degrees, yaw +left, pitch +up."""
    if kind == "quick":
        return [(0.0, 0.0, 0)]
    if kind == "five":
        return [(0.0, 0.0, 0), (12.0, 0.0, 0), (-12.0, 0.0, 0), (0.0, 9.0, 0), (0.0, -9.0, 0)]
    out = []
    n = 8 if own else 6
    for rnd in range(3):
        out.append((0.0, 0.0, rnd))
        rx, ry = OWN_RING if own else (RING, RING)
        rx, ry = rx * RING_SCALE[rnd], ry * RING_SCALE[rnd]
        for i in range(n):
            a = math.radians(-90 + rnd * 20 + i * 360 / n)  # as the probe: x right, y down
            x, y = rx * math.cos(a), ry * math.sin(a)
            out.append((-x, -y, rnd))
    return out


# Why SteamVR's samples for a look were dropped (gazecal.steady_samples' counts) -> (short, long):
# short for the small panel, long for the calibration's. FIT_HINT goes after the ones the
# headset's fit causes, in the calibration's panel.
STEAM_REASONS = {"lost_left": ("left eye lost", "SteamVR lost your left eye"),
                 "lost_right": ("right eye lost", "SteamVR lost your right eye"),
                 "lost_both": ("both eyes lost", "SteamVR lost both eyes"),
                 "blink": ("blinked", "you blinked"),
                 "vergence": ("eyes disagreed", "SteamVR's two eyes disagreed")}
FIT_HINT = "check the headset fit"
ACCEPT_WAIT = 1.5      # seconds after a click with no capture before the panel says what it waits for
OWN_GONE = 0.5         # seconds without our tracker's gaze before a full calibration goes blind (see the top)


def reject_reason(reply, why):
    """Why a dot wasn't taken -> (short, long, fit): our tracker's reply (`reply`), or SteamVR's
    drop counts (`why`, when `reply` is None). `fit`: the headset's fit is the likely cause."""
    if reply is None:
        if not why:
            return "no reading", "SteamVR sent no reading for that look", False
        key = max(why, key=why.get)
        return *STEAM_REASONS[key], key.startswith("lost")
    words = reply.removeprefix("fail ").split()
    # ft-eyes: "fail the left eye moved (4.2 px)", "fail neither eye was seen enough (right 3
    # frames, left 0 frames)"; one eye seen is enough for a dot (and its answer is "ok ...")
    if reply.startswith("fail neither eye was seen"):
        return "eyes not seen", "our tracker saw neither eye well enough", True
    if len(words) >= 3 and words[0] == "the" and words[2] == "eye":
        eye = words[1]
        if "seen" in words:
            return f"{eye} eye not seen", f"our tracker saw your {eye} eye in only {words[-2]} frames", True
        if "moved" in words:
            return f"{eye} eye moved", f"your {eye} eye moved while you looked", False
    if reply.startswith("looked away"):  # gazecheck's own (looked_away): SteamVR's eyes were elsewhere
        return "looked away", "you looked away from the dot (by SteamVR's eyes)", False
    if not reply:
        return "no answer", "our tracker didn't answer", False
    if reply.startswith("our tracker isn't running"):
        return "tracker not running", "our tracker isn't running", False
    text = reply.removeprefix("fail ")
    return text[:24], f"our tracker said: {text}", False


# The panel's sizes for each check (ft-gazepanel.cpp's kQuickDeg, kFiveDeg, kFullDeg): width in
# degrees, and height / width. Every dot of a check must fit its panel (off_panel).
PANEL_DEG = {"quick": (16.0, 1.0), "five": (40.0, 0.75), "full": (64.0, 0.75)}


def off_panel(kind, own):
    """The dots of a check that wouldn't show whole on its panel: the panel's projection
    (ft-gazepanel's ToPixel), with a degree to spare for the dot's ring."""
    wdeg, aspect = PANEL_DEG[kind]
    half = math.tan(math.radians(wdeg / 2))
    m = math.tan(math.radians(1.0)) / (2 * half)
    out = []
    for yaw, pitch, _ in check_dots(kind, own):
        x = 0.5 - math.tan(math.radians(yaw)) / (2 * half)
        y = 0.5 - math.tan(math.radians(pitch)) / math.cos(math.radians(yaw)) / (2 * half) / aspect
        if not (m <= x <= 1 - m and m / aspect <= y <= 1 - m / aspect):
            out.append((yaw, pitch))
    return out


def spread(points):
    """The median point and the spread around it (1.4826 x the median distance: a standard
    deviation that one stray sample can't move far)."""
    mx = statistics.median(p[0] for p in points)
    my = statistics.median(p[1] for p in points)
    return 1.4826 * statistics.median(math.hypot(p[0] - mx, p[1] - my) for p in points), (mx, my)


def write_gaze(on, path=CONF):
    """POINTER_GAZE=1|0 in the config, every other line kept (ft_conf.set_value)."""
    ft_conf.set_value("POINTER_GAZE", "1" if on else "0", str(path))


def ask(addr, command, timeout=1.0):
    """A command to a local datagram socket, and its reply ("" without one)."""
    return ftipc.ask(addr, command, timeout) or ""


def screens_mode():
    """From ft-screens' "state": its visibility mode in effect, whether its switch shows the
    screens, and how many times the switch changed (None from an older ft-screens); None
    without an answer. In a VR game with ingames hide, "always" works as "dashboard"
    (ft-screens' EffectiveMode), whose switch is off. Read as "always", the screens counted as
    shown, and the show at a calibration's close turned the switch on over the game.
    An older ft-screens doesn't say whether a game runs: its mode as is."""
    st = ask(SCREENS, "state", 0.5).split()
    if len(st) < 3 or st[0] != "ok":
        return None
    mode = "dashboard" if st[1] == "always" and st[7:9] == ["1", "hide"] else st[1]
    gen = st[9] if len(st) > 9 else None
    return mode, (st[2] == "0") if mode == "always" else (st[2] == "1"), gen


def show_screens(mode, gen):
    """The show after a full calibration's hide, unless something moved the switch since its
    hide (gen: a VR game that started or ended, a settings change, the user's hotkey, a new
    ft-screens), which then decides. Without the count (an older ft-screens), unless
    the mode in effect changed."""
    now = screens_mode()
    if now is not None and gen not in (None, "", "-") and now[2] is not None and now[2] != gen:
        return "left as they are (their switch moved since the calibration hid them)"
    if now is not None and mode and now[0] != mode:
        return f"left as they are (the mode in effect went from {mode} to {now[0]})"
    return ask(SCREENS, "show", 0.5) or "no reply"


def pill_terms(own, sd=PILL_SD):
    """The fit pill's reading from ft-eyes' status: {"up", "left"} degrees (fitcoach.assess's
    terms), the headset's slip (each eye's own part left out: slipfilter.py) once its filter
    is sure to `sd`; None till then (just put on, before a steady look or a click: "Look
    straight ahead")."""
    h = own.get("headset") or {}
    if not h.get("slip_deg") or h.get("slip_sd") is None or h["slip_sd"] > sd:
        return None
    return {"up": h["slip_deg"][1], "left": h["slip_deg"][0]}


class Checks:
    def __init__(self, svc, sel):
        self.svc = svc
        self.sel = sel
        self.out = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM | socket.SOCK_CLOEXEC | socket.SOCK_NONBLOCK)
        self.out.bind("")  # the panel's and the helper's replies come back here
        sel.register(self.out, selectors.EVENT_READ, "checks")
        self.check = None
        self.gaze_on = None
        self.headset = None      # someone wears it (the helper's "worn"), False "away", None unknown
        self.gaze_heard = 0.0
        self.pending = None      # (command words, when): asked for while the gaze service idled
        self.full_armed = True    # gaze mode on without a calibration opens the full one (need_full)
        self.full_blocked = None  # why it can't open now
        self.full_retry_at = 0.0
        self.full_failed = None   # why the last calibration failed (too few dots), for problem()
        self.last_quick = 0.0
        self.sample_at = 0.0     # the tracker last sent anything
        self.seen_at = 0.0       # eyes last seen (SteamVR's tracker's variance for them, "unc")
        self.away = True         # no eyes for AWAY_MIN: their coming back is the headset going on
        self.back_since = None
        self.reseat_seen = False
        self.after_quick = None
        self.panel_proc = None
        self.panel_restart_at = 0.0
        self.screens_shown = None
        self.screens_mode = None  # ft-screens' visibility mode in effect when a full calibration hid them
        self.screens_gen = None   # and its switch's change count after the hide
        self.last_progress = 0.0
        self.asking = None       # (socket, deadline, done): a command to ft-eyes waiting for its reply
        self.watch = (None, False)  # (frametop.conf's mtime, GAZE_FIT_WATCH on)
        self.pill = fitpill.Pill()
        self.puton = None        # (putonpill.PutOnPill, its coach) just after the headset went on
        self.pill_at = 0.0           # last read
        self.button = tripletap.Watcher(log)   # the headset button while a panel is up: a press clicks, three close
        if SCREENS_HIDDEN.exists():
            # An ft-gazed before this one died during a full calibration, with the screens
            # hidden: nothing else shows them (ft-screens' hide has no lease). One that isn't
            # running shows them anyway when it starts.
            try:
                mode, gen = (SCREENS_HIDDEN.read_text().split() + ["", ""])[:2]
            except OSError:
                mode, gen = "", ""
            log(f"a calibration the last gaze service ran hid Frametop's screens: {show_screens(mode, gen)}")
            SCREENS_HIDDEN.unlink(missing_ok=True)

    @property
    def active(self):
        return self.check is not None

    def mark_hidden(self, gen):
        """SCREENS_HIDDEN, for a full calibration that hides shown screens: their mode in effect,
        and their switch's change count after the hide ("-" before it, or from an older
        ft-screens)."""
        if not self.screens_shown:
            return
        try:
            SCREENS_HIDDEN.parent.mkdir(parents=True, exist_ok=True)
            SCREENS_HIDDEN.write_text(f"{self.screens_mode} {gen}\n")
        except OSError as e:
            log(f"can't mark the screens hidden ({e}): a crash now would leave them hidden")

    # --- The panel process ---

    def start_panel(self):
        if not PANEL_PROG.exists():
            log(f"ft-gazepanel isn't built: run {REPO}/gaze/build.sh")
            self.panel_restart_at = time.monotonic() + 60
            return
        env = dict(os.environ)
        env["XDG_RUNTIME_DIR"] = f"/run/user/{os.getuid()}"
        self.panel_proc = subprocess.Popen([str(REPO / "scripts" / "in-box"), str(PANEL_PROG), "--watch-stdin"],
                                           env=env, stdin=subprocess.PIPE, stdout=subprocess.DEVNULL,
                                           stderr=subprocess.PIPE, start_new_session=True)
        os.set_blocking(self.panel_proc.stderr.fileno(), False)
        self.sel.register(self.panel_proc.stderr, selectors.EVENT_READ, "panel")
        log("ft-gazepanel started")

    def read_panel(self):
        try:
            data = os.read(self.panel_proc.stderr.fileno(), 65536)
        except BlockingIOError:
            return
        if not data:
            log(f"ft-gazepanel stopped (exit {self.panel_proc.poll()}); again in {PANEL_RETRY:.0f} s")
            self.stop_panel()
            self.panel_restart_at = time.monotonic() + PANEL_RETRY
            if self.check:
                self.close("the panel stopped")
            return
        for line in data.decode("utf-8", "replace").splitlines():
            if line.strip():
                log(line)

    def stop_panel(self):
        if not self.panel_proc:
            return
        try:
            self.sel.unregister(self.panel_proc.stderr)
        except (KeyError, ValueError):
            pass
        if self.panel_proc.stdin and not self.panel_proc.stdin.closed:
            self.panel_proc.stdin.close()
        try:
            self.panel_proc.wait(timeout=2)
        except subprocess.TimeoutExpired:
            try:
                os.killpg(self.panel_proc.pid, signal.SIGTERM)
            except ProcessLookupError:
                pass
        self.panel_proc = None

    def show_panel(self, kind):
        """Opens the panel as kind, with the way out at its bottom: three presses of the headset
        button close it (button_tick), for someone whose clicks and pinches it can't take."""
        self.to_panel(f"show {kind}")
        self.to_panel(f"keys {STUCK}")

    def to_panel(self, command):
        try:
            self.out.sendto(command.encode(), PANEL)
        except OSError:
            pass

    def to_helper(self, command):
        try:
            self.out.sendto(command.encode(), POINTER)
        except OSError:
            pass

    def on_readable(self):
        """Replies on our socket: the helper's "ok on|off [worn|away]" to "gaze ? headset" (an
        older helper leaves the headset out); the panel's are dropped."""
        while True:
            try:
                words = self.out.recv(4096).decode("utf-8", "replace").split()
            except (BlockingIOError, OSError):
                return
            if words[:1] == ["ok"] and len(words) in (2, 3) and words[1] in ("on", "off"):
                on = words[1] == "on"
                headset = None if len(words) == 2 else words[2] == "worn"
                was = (self.gaze_on, self.headset)
                self.gaze_on, self.headset, self.gaze_heard = on, headset, time.monotonic()
                if on and was[0] is False:
                    self.on_gaze_on()
                if was != (on, headset):
                    self.svc.update_awake()

    def ask_eyes(self, command, timeout, done):
        """A command to ft-eyes whose reply comes later: done(reply) runs from on_eyes_reply, or with
        "" after `timeout` (tick), as ask() gives without one. ask() held the whole service up to 3 s
        a dot (calib-point) and 10 s at the end (calib-fit): the gaze stopped, and the helper's 3 s
        calpanel lease ran out, so the pointer came back and a click went to the desktop behind the
        panel. Each command has its own socket, so a late reply can't be taken for the next one."""
        self.drop_ask()
        s = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM | socket.SOCK_CLOEXEC | socket.SOCK_NONBLOCK)
        try:
            s.bind("")
            s.sendto(command.encode(), EYES)
        except OSError:
            s.close()
            done("")
            return
        self.sel.register(s, selectors.EVENT_READ, "eyes_reply")
        self.asking = (s, time.monotonic() + timeout, done)

    def on_eyes_reply(self, sock):
        if not self.asking or self.asking[0] is not sock:
            return  # dropped already (closed, or timed out in this loop)
        try:
            reply = sock.recv(4096).decode("utf-8", "replace")
        except BlockingIOError:
            return
        except OSError:
            reply = ""
        done = self.asking[2]
        self.drop_ask()
        done(reply)

    def drop_ask(self):
        if not self.asking:
            return
        s = self.asking[0]
        self.asking = None
        try:
            self.sel.unregister(s)
        except (KeyError, ValueError):
            pass
        s.close()

    # --- State ---

    def calibrated(self):
        """Does the tracker in use have a calibration? None: our tracker hasn't said yet."""
        svc = self.svc
        kind = svc.kind
        if kind == "own":
            if time.monotonic() - svc.own_at > 5 or not svc.own:
                return None
            return bool((svc.own.get("calibration") or {}).get("dots"))
        if kind == "eyes":
            # (One-eyed mode reads the eye's own source before its calibration too: ft-gazed's kind)
            return all(svc.models[e].samples for e in svc.sides)
        return svc.models[svc.source].samples > 0

    def eyes_seen(self, within=1.0):
        return time.monotonic() - self.seen_at < within

    def can_run(self):
        """Someone's in the headset and the tracker is sending. Our tracker sends no gaze before
        its first calibration: then ft-eyes answering (calibrated() is False only once it has)
        is enough, since the calibration is what it needs (see "first calibration" at the top)."""
        if self.blind():
            return self.eyes_seen()
        return self.eyes_seen() and time.monotonic() - self.svc.last_sample < 2

    def blind(self):
        """Our tracker is in use, running, and not calibrated yet: it has no gaze to send."""
        return self.svc.kind == "own" and self.calibrated() is False

    def on_gaze_on(self):
        self.full_armed = True
        self.need_full("gaze mode came on without a calibration")

    def need_full(self, reason):
        """Gaze mode is on without a calibration: open the full one, once per arming (see the top),
        or note why it can't open."""
        cal = self.calibrated()
        if cal:
            self.full_armed = True  # missing one later (the other tracker picked) is news again
        if not self.gaze_on or self.check or not self.full_armed or cal is not False:
            self.full_blocked = None
            return
        now = time.monotonic()
        if not self.can_run() and self.svc.waking():
            return  # the tracker is still starting (the service idled)
        if not self.can_run():
            why = ("the eye tracker isn't sending" if now - self.svc.last_sample >= 2 and not self.blind()
                   else "no eyes seen (is the headset on?)")
        elif now < self.full_retry_at:
            return
        else:
            reply = self.start("full", reason)
            why = None if reply == "ok" else reply.removeprefix("error ")
            if why:
                self.full_retry_at = now + FULL_RETRY
        if why and why != self.full_blocked:
            log(f"the calibration can't open: {why}")
        self.full_blocked = why
        if not why:
            self.full_armed = False

    def problem(self):
        """Why gaze mode, on, can't follow your eyes yet, or None. Our tracker not having said
        yet is None: Input Settings has its own line for our tracker."""
        if not self.gaze_on:
            return None
        svc = self.svc
        if oneeye.conflict(svc.one_eye, svc.one_eye_by, svc.steam_one):
            # SteamVR's tracker reads nothing for the eye One-eyed mode goes by: not its gaze,
            # and not the openness our tracker's blinks come from.
            mine, theirs = oneeye.SIDES[svc.one_eye], oneeye.SIDES[svc.steam_one]
            return (f"One-eyed mode goes by your {mine} eye, but SteamVR tracks only your {theirs} (Track "
                    "Dominant Eye Only in SteamVR's settings). Turn that off, or set its dominant eye to "
                    f"the {mine}")
        own = self.svc.kind == "own"
        if self.svc.mmap_unknown and (not own or self.calibrated() is False):
            # ft-gaze can't read SteamVR's tracker (EyeFile::Detect in ft-gaze.cpp): not its gaze,
            # and not the eyes it sees, which our tracker's calibration waits for.
            return ("SteamVR's eye data has a layout Frametop doesn't know (after a SteamOS update?), so "
                    + ("the calibration can't open" if own else "SteamVR's eye tracker can't be used")
                    + ". A newer Frametop may know it")
        if self.calibrated() is not False:
            return None
        if self.check and self.check["kind"] == "full":
            return "Not calibrated yet: the calibration is open in the headset"
        if self.full_blocked:
            return f"Not calibrated, and the calibration can't open: {self.full_blocked}"
        if not self.full_armed:
            if self.full_failed:
                return f"Not calibrated: the calibration failed (most dots: {self.full_failed}). Use Calibrate"
            return "Not calibrated: the calibration closed unfinished. Use Calibrate"
        return "Not calibrated: the calibration opens in the headset"

    def auto_quick(self, reason):
        now = time.monotonic()
        if self.check or not self.gaze_on or not self.can_run() or self.calibrated() is not True:
            return
        if now - self.last_quick < QUICK_COOLDOWN:
            log(f"quick check skipped ({reason}): one ran {now - self.last_quick:.0f} s ago")
            return
        self.start("quick", reason)

    def fit_watch(self):
        """GAZE_FIT_WATCH=1 in frametop.conf: the put-on check and the fit pill (see the top)."""
        try:
            m = CONF.stat().st_mtime_ns
        except OSError:
            m = None
        if m != self.watch[0]:
            on = ft_conf.read(str(CONF)).get("GAZE_FIT_WATCH") == "1"
            if on != self.watch[1]:
                log(f"fit watch {'on' if on else 'off'}")
            self.watch = (m, on)
        return self.watch[1]

    def panel_ipd(self):
        """SteamVR's IPD setting (metres) from the panel, or None."""
        words = ask(PANEL, "ipd", 0.3).split()
        try:
            return float(words[1]) if words[:1] == ["ok"] and float(words[1]) > 0 else None
        except (IndexError, ValueError):
            return None

    # --- Running a check ---

    def start(self, kind, reason):
        svc = self.svc
        if self.check:
            return "error a check is running"
        if not self.panel_proc:
            return "error the panel isn't running (gaze/build.sh builds it)"
        if kind == "fit":
            return self.start_fit(reason)
        if not self.can_run():
            return "error the headset is off or the tracker isn't sending"
        own = svc.kind == "own"
        blind = self.blind()
        if blind and kind != "full":
            return "error our tracker isn't calibrated yet: use Calibrate"
        if kind == "full" and own:
            reply = ask(EYES, "calib-start", 3.0)
            if not reply.startswith("ok"):
                log(f"calibration not started: our tracker says {reply or 'nothing'}")
                return f"error our tracker: {reply or 'no reply'}"
        now = time.monotonic()
        self.check = {"kind": kind, "reason": reason, "own": own, "dots": check_dots(kind, own), "i": 0,
                      "started": now, "shown": now, "run": [], "accept": False, "done_at": None, "tries": 0,
                      "skipped": 0, "captured": 0, "points": {}, "reasons": {}, "fit_reasons": set(), "note": "",
                      "blind": blind, "fusion": [], "away_dots": [], "away_off": False, "steam_offsets": [],
                      "own_at": now, "run_blind": blind, "went_blind": False}
        log(f"{kind} check: {reason}" + (" (our tracker's first: no gaze yet, so each click takes the look "
                                         "up to it)" if blind else ""))
        self.pill.close(now)   # the check's panel replaces the fit pill
        self.end_puton("a check opened")
        self.drop_ask()        # (a pill's reading: the check's clicks wait while one is out)
        if kind == "quick" and reason == PUTON_REASON:
            self.start_puton(now)
        if kind == "full":
            st = screens_mode()
            if st is not None:
                self.screens_mode, self.screens_shown, _ = st
                self.mark_hidden("-")  # before the hide, so a crash can't leave them hidden unmarked
                ask(SCREENS, "hide brief", 0.5)  # (brief: not a hide of yours, which lasts through a game)
                after = screens_mode()
                self.screens_gen = after[2] if after else None
                self.mark_hidden(self.screens_gen or "-")
        self.to_helper("calpanel 1")
        off = off_panel(kind, own)
        if off:
            log(f"{kind} check: {len(off)} dots off its panel: {off}")
        self.show_panel(kind)
        self.show_dot()
        if kind == "quick":
            self.last_quick = now
        return "ok"

    def start_fit(self, reason):
        # Eyes lost are what it's there to show, so it needs only the tracker sending.
        if time.monotonic() - self.sample_at > 2:
            return "error the headset is off or the eye tracker isn't sending"
        now = time.monotonic()
        # The eye SteamVR ignores, or One-eyed mode leaves out: its losses say nothing of the fit.
        ignore = None if self.svc.one_eye is None else 1 - self.svc.one_eye
        self.check = {"kind": "fit", "reason": reason, "own": False, "dots": [], "i": 0, "started": now, "shown": now,
                      "run": [], "accept": False, "done_at": None, "tries": 0, "skipped": 0, "captured": 0,
                      "points": {}, "fit": FitCheck(ignore=ignore, one_eyed=self.svc.one_eye_by == oneeye.FRAMETOP), "drawn": {}, "drawn_at": 0.0, "step": None,
                      "coach": self.new_coach()}
        log(f"fit check: {reason}")
        self.pill.close(now)
        self.drop_ask()
        if self.check["coach"]:
            self.check["coach"]["ipd"] = self.panel_ipd()
        self.to_helper("calpanel 1")
        self.show_panel("fit")
        self.to_panel("title Headset fit: adjust the headset while you watch")
        self.to_panel("text Left click, Enter or pinch: guided check · Right click or Meta+K: done")
        return "ok"

    def new_coach(self):
        """The fit coach's part of the fit check, or None without our tracker (or its reference)."""
        if not self.svc.own_installed():
            return None
        ref = fitcoach.Reference.load()
        if ref is None:
            log(f"fit coach: no reference ({fitcoach.REFERENCE})")
            return None
        baseline = fitcoach.load_baseline()
        return {"ref": fitcoach.own_reference(baseline, ref), "baseline": baseline, "reading": None, "summary": None,
                "looks": deque(), "centred": False, "logged": None, "ipd": None, "good": None}

    def coach(self):
        """The fit coach running: the check's, or the put-on pill's (None without either)."""
        if self.check:
            return self.check.get("coach")
        return self.puton[1] if self.puton else None

    def coach_feed(self, s, now):
        k = self.coach()
        m1 = s["src"].get("mmap1") or {}
        if k is None or "hy" not in m1:
            return
        k["looks"].append((now, m1["hy"], m1["hp"]))
        while k["looks"] and k["looks"][0][0] < now - fitcoach.WINDOW:
            k["looks"].popleft()

    def coach_tick(self, now):
        """Keeps ft-eyes running and asks it for the last second of finds; judged when centred."""
        k = self.coach()
        if k is None:
            return
        svc = self.svc
        svc.eyes_until = max(svc.eyes_until, now + COACH_LEASE)
        looks = k["looks"]
        k["centred"] = (len(looks) >= 10 and looks[-1][0] - looks[0][0] > 0.8 * fitcoach.WINDOW
                        and all(math.hypot(y, p) <= COACH_CENTRE for _, y, p in looks))
        if self.asking:
            if now >= self.asking[1]:
                self.drop_ask()
            return
        if not svc.eyes_proc:
            k["summary"] = None
            return
        centred = k["centred"]

        def got(reply):
            try:
                summary = {int(cam): v for cam, v in json.loads(reply).items()}
            except (ValueError, AttributeError):
                k["summary"] = None
                return
            k["summary"] = summary
            if centred and self.coach() is k:
                k["reading"] = fitcoach.assess(summary, k["ref"], ipd=k["ipd"], baseline=k["baseline"],
                                               previous=k["reading"])
                if k["reading"]["state"] == "ok":
                    k["good"] = summary   # (the fit check keeps the last as your saved fit)
        self.ask_eyes("fit", 0.4, got)

    def coach_lines(self):
        """The fit coach's hints for the panel (first), or [] without it."""
        c = self.check
        k = c.get("coach")
        if k is None:
            return []
        if k["summary"] is None:
            return ["Headset position: starting our eye tracker..."]
        if not k["centred"]:
            if k["reading"] is None:
                return ["Headset position: look straight ahead for a moment."]
            return [f"Headset position (when you last looked straight ahead): {self.coach_words(k['reading'])}"]
        return [f"Headset position: {self.coach_words(k['reading'])}"] if k["reading"] else []

    @staticmethod
    def coach_words(r):
        if r["state"] == "waiting":
            # (One-eyed mode: ft-eyes' fit names only the eye it tracks)
            eyes = list(r["eyes"].values())
            return f"waiting for your {eyes[0]['name']} eye." if len(eyes) == 1 else "waiting for both eyes."
        hints = " ".join(h["text"] for h in r["hints"][:2])
        if r["state"] == "ok":
            words = "good." + (f" {hints}" if hints else "")
        else:
            words = hints or "a little off."
        if r["provisional"] and r["against"] == "reference":
            words += " (A first guess: measured on one face so far.)"
        return words

    # --- The put-on check (the fit watch: see the top) ---

    def start_puton(self, now):
        c = self.check
        if not self.fit_watch():
            return
        k = self.new_coach()
        if k is None or not k["baseline"]:
            if k is not None:
                log("put-on check: no saved fit yet (Check headset fit saves a good one)")
            return
        k["ipd"] = self.panel_ipd()
        c["coach"] = k
        c["puton"] = {"state": "reading", "until": now + PUTON_READ, "since": now, "lines": None}
        log("put-on check: reading the fit against your saved one")

    def puton_holds(self, c):
        """The put-on check holds the quick check's dot (reading, or the headset moved)."""
        return (c.get("puton") or {}).get("state") in ("reading", "moved")

    def puton_tick(self, now):
        c = self.check
        pu, k = c["puton"], c["coach"]
        if not self.puton_holds(c):
            return   # (no more asks: the quick check skips samples while one waits)
        self.coach_tick(now)
        if c["accept"]:
            self.puton_done("the dot taken as the headset sits (a click)")
            return
        r = k["reading"] if k["centred"] and k["summary"] is not None else None
        if r is not None and r["state"] == "waiting":
            r = None
        if pu["state"] == "reading":
            if r is None:
                if now > pu["until"]:
                    self.puton_done("no straight-ahead reading in time; the dot is taken as usual")
                return
            if not fitcoach.moved(r):
                self.puton_done("the headset sits as your saved fit")
                return
            pu["state"], pu["since"] = "moved", now
            log("put-on check: the headset moved since your saved fit: terms "
                + ", ".join(f"{n} {v:+.1f}" for n, v in r["terms"].items()))
            self.show_panel("five")   # wider: the hints don't fit quick's square
            self.to_panel("title The headset sits differently from your saved fit")
            self.show_dot()
            self.puton_lines(r)
            return
        if r is not None and not fitcoach.moved(r):
            self.note("Good: it's back where it was")
            self.puton_done("the headset is back as your saved fit")
            return
        if r is not None:
            self.puton_lines(r)
        if now - pu["since"] > PUTON_TIMEOUT:
            self.puton_done(f"not back after {PUTON_TIMEOUT:.0f} s: the dot is taken as the headset sits")

    def puton_lines(self, r):
        """What to move, in the panel: the position hint at the bottom, a changed IPD over it."""
        pu = self.check["puton"]
        ipd = next((h["text"] for h in r["hints"] if h["key"] == "ipd-changed"), "")
        pos = fitcoach.position_hint(r["terms"])
        lines = (pos["text"] if pos else "Move the headset back where it sat, then look at the dot", ipd)
        if lines != pu["lines"]:
            pu["lines"] = lines
            self.to_panel(f"text {lines[0]}")
            self.note(lines[1])

    def puton_done(self, why):
        c = self.check
        now = time.monotonic()
        c["puton"]["state"], c["puton"]["why"] = "done", why
        log(f"put-on check: {why}")
        c["run"], c["started"], c["shown"] = [], now, now   # the quick check's own time starts now
        if c["puton"]["lines"]:
            self.to_panel("text Look at the dot")

    # --- The fit pill (the fit watch: see the top) ---

    def pill_tick(self, now):
        """While no check runs: where the headset sits (ft-eyes' slip) and the pill (gaze/fitpill.py)."""
        if self.asking and now >= self.asking[1]:
            self.drop_ask()
        if now - self.pill_at < PILL_EVERY:
            return
        self.pill_at = now
        if self.puton:
            self.puton_pill_tick(now)
            return
        svc = self.svc
        own = svc.own if now - svc.own_at < 3 else {}
        on = (svc.kind == "own" and svc.eyes_proc is not None and own and self.gaze_on
              and self.headset is not False and not self.check and self.fit_watch())
        if not on:
            self.pill_send(self.pill.close(now))
            return
        if self.pill.shown:
            svc.tell_own(f"adjusting {PILL_ADJUST}")   # you're moving it: the slip may change fast
            svc.tell_own("status")                      # (read again next tick: closer than each second)
        self.pill_send(self.pill.step(now, pill_terms(own, PILL_FOLLOW_SD if self.pill.shown else PILL_SD)))

    # --- The put-on pill (the fit watch, our tracker: putonpill.py) ---

    def pill_first(self):
        """With our tracker and the fit watch, the put-on pill replaces the quick check when the
        headset goes on (or ft-eyes reseats): the slip filter and clicks keep the gaze right as
        it sits. GAZE_PUTON_QUICK=1 keeps the quick check."""
        return (self.svc.kind == "own" and self.fit_watch()
                and ft_conf.read(str(CONF)).get("GAZE_PUTON_QUICK") != "1")

    def went_on(self, now):
        if not self.pill_first():
            self.auto_quick(PUTON_REASON)
            return
        if self.check or not self.gaze_on or self.calibrated() is not True:
            return
        k = self.new_coach()
        if k is None or not k["baseline"]:
            log("put-on: no saved fit to compare with (a full calibration saves one); clicks set the slip")
            return
        k["ipd"] = self.panel_ipd()
        self.pill_send(self.pill.close(now))
        self.end_puton("put on again")
        self.puton = (putonpill.PutOnPill(now), k)
        log("put-on: the fit pill reads the fit against your saved one (GAZE_PUTON_QUICK=1 for the quick check)")

    def puton_pill_tick(self, now):
        p, k = self.puton
        if not self.eyes_seen(PUTON_GONE) or not self.gaze_on:
            self.end_puton("the eyes went or gaze mode went off")
            return
        self.coach_tick(now)
        if p.moved:
            self.svc.tell_own(f"adjusting {PILL_ADJUST}")   # you're moving it: the slip may change fast
        for change in p.step(now, k["reading"] if k["centred"] and k["summary"] is not None else None):
            self.pill_send(change)
        if p.done:
            self.end_puton(p.why)

    def end_puton(self, why):
        if not self.puton:
            return
        p = self.puton[0]
        for change in p.close():
            self.pill_send(change)
        self.puton = None
        self.drop_ask()
        log(f"put-on pill: {p.why or why}")

    def pill_send(self, change):
        if change is None:
            return
        if change[0] == "hide":
            log("fit pill: closed")
            self.to_panel("hide")
            return
        if change[0] == "show":
            self.to_panel("show pill")
        self.to_panel(f"mark {change[2] or 'none'}")
        self.to_panel(f"text {change[1]}")
        log(f"fit pill: {change[1]}")

    def save_seating(self):
        """After a full calibration of our tracker: its seating as your saved fit (fitcoach)."""
        own = self.svc.own if time.monotonic() - self.svc.own_at <= 5 else {}
        if own.get("feature", "pupil") != "pupil":
            log("saved fit: the calibration's seating needs the pupil finder (an eye net's dots aren't pupils)")
            return
        seating = fitcoach.seating_from_dots(fitcoach.read_dots(), ipd=self.panel_ipd())
        if seating is None:
            log("saved fit: no seating from the calibration's dots")
            return
        try:
            fitcoach.save_baseline(seating)
        except OSError as e:
            log(f"saved fit: can't save the calibration's seating: {e}")
            return
        log(f"saved fit: the calibration's seating saved as your fit ({fitcoach.BASELINE})")

    def fit_tick(self, now):
        c = self.check
        fit = c["fit"]
        self.coach_tick(now)
        # The guided check: its dots at head-relative directions in the panel (the probe's
        # screen fractions, spread over the middle of the panel), and its looks as the title.
        step = fit.guide_step(now)
        key = None if step is None else (step[0], step[1])
        if key != c["step"]:
            c["step"] = key
            if step is None:
                self.to_panel("dot 0 0 off")
                self.to_panel("title Headset fit: adjust the headset while you watch")
            elif step[0] == "dot":
                fx, fy = step[1]
                self.to_panel(f"dot {(0.5 - fx) * 32:.2f} {(0.5 - fy) * 24:.2f} look")
                self.to_panel("title Look at the dot")
            else:
                self.to_panel("dot 0 0 off")
                self.to_panel(f"title {step[1]}")
        if now - c["drawn_at"] < FIT_EVERY:
            return
        c["drawn_at"] = now
        drawn = c["drawn"]
        for k in (0, 1):
            word, (r, g, b) = fit.status(k)
            sig, seen = fit.signal(k), fit.tracked_share(k, now)
            cmd = (f"eye {k} {r:.2f} {g:.2f} {b:.2f} {-1 if sig is None else round(sig, 1):g} "
                   f"{-1 if seen is None else round(seen * 20) / 20:g} {word.capitalize()}")
            if drawn.get(k) != cmd:
                drawn[k] = cmd
                self.to_panel(cmd)
        if fit.have_eye_data and fit.samples < 3 * MIN_REGION:
            hints = ["Look around slowly: up, down, left and right. Or left click, press Enter or pinch for a guided check."]
        else:
            hints = fit.hints()
        hints = self.coach_lines() + hints
        lines = [line for h in hints for line in wrap(h, FIT_HINT_WIDTH)][:8]
        cmd = "hints " + "|".join(lines)
        if drawn.get("hints") != cmd:
            drawn["hints"] = cmd
            self.to_panel(cmd)

    def show_dot(self):
        c = self.check
        yaw, pitch, rnd = c["dots"][c["i"]]
        if c["kind"] == "full":
            self.to_panel(f"bg {ROUND_BG[rnd]}")
            self.to_panel(f"title Gaze calibration: {ROUND_NAMES[rnd]} round, {rnd + 1} of 3")
            self.to_panel("text Look at the dot, then left click, press Enter or pinch. Right click or Meta+K: stop")
        elif c["kind"] == "five":
            self.to_panel(f"text Look at the dot, then click, Enter or pinch ({c['i'] + 1} of {len(c['dots'])})")
        else:
            self.to_panel("text Look at the dot")
        self.to_panel(f"dot {yaw:.3f} {pitch:.3f} look")
        self.last_progress = None
        c["shown"] = time.monotonic()
        c["run"], c["accept"], c["done_at"], c["accept_at"] = [], False, None, None

    def on_sample(self, s):
        self.sample_at = time.monotonic()
        if self.pending:
            self.run_pending()
        unc = (s["src"].get("mmap1") or {}).get("unc")
        one = self.svc.one_eye
        if unc and (min(unc) if one is None else unc[one]) <= EYE_LOST:
            self.seen_at = time.monotonic()
            if self.away and self.back_since is None:
                self.back_since = self.seen_at
        c = self.check
        if c and c["kind"] == "fit":
            c["fit"].feed(s, self.sample_at)
            self.coach_feed(s, self.sample_at)
            return
        if c and self.puton_holds(c) or not c and self.puton:
            self.coach_feed(s, self.sample_at)
        if not c or c["done_at"] or self.asking:
            return  # (asking: ft-eyes has this dot's look, or the fit)
        if c["own"]:
            src = s["src"].get("own") or {}
            if "hy" in src:
                c["own_at"] = self.sample_at
            # Our tracker's first calibration: no gaze yet, so the dot stands in for it (the
            # gaze can't seem to move) and a click takes the look up to it. ft-eyes checks
            # the pupils held still (see the top). A full calibration does the same while ours
            # sends no gaze: its calibration maps only the eye you've closed.
            blind = c["blind"] or (c["kind"] == "full" and self.sample_at - c["own_at"] > OWN_GONE)
            if blind != c["run_blind"]:
                c["run"].clear()  # the dot standing in and our gaze aren't one look
                c["run_blind"] = blind
                if blind and not c["went_blind"]:
                    c["went_blind"] = True
                    log(f"{c['kind']} check: our tracker sends no gaze (its calibration's eyes aren't seen): "
                        "each click takes the look up to it")
            if blind:
                yaw, pitch, _ = c["dots"][c["i"]]
                src = {"hy": yaw, "hp": pitch}
        else:
            # One-eyed mode: that eye's own reading, since SteamVR's combined gaze has the other in it.
            alone = self.svc.sides[0] if self.svc.one_eye_by == oneeye.FRAMETOP else None
            src = s["src"].get(alone or "mmap1") or {}
            if "hy" not in src and not alone:
                per = [s["src"].get(n) or {} for n in ("left", "right")]
                per = [p for p in per if "hy" in p]
                src = {"hy": statistics.fmean(p["hy"] for p in per), "hp": statistics.fmean(p["hp"] for p in per)} if per else {}
        if "hy" not in src:
            return
        now = time.monotonic()
        c["gaze_at"] = now
        if now < c["shown"] + CHECK_SETTLE or self.puton_holds(c):
            return
        g = (src["hy"], src["hp"])
        run = c["run"]
        if run:
            recent = run[-30:]
            my, mp = statistics.median(p[2] for p in recent), statistics.median(p[3] for p in recent)
            if math.hypot(g[0] - my, g[1] - mp) > 2.5 * CHECK_SPREAD:
                run.clear()  # the eyes moved on (a saccade, a blink): start over
        run.append((now, s, g[0], g[1]))
        window = [p for p in run if p[0] >= now - CHECK_WINDOW]
        held = now - run[0][0]
        # The quick check's ring fills in quarters: each step is a new picture for the panel, so
        # few of them keep it solid. The others wait for the click (see the top): no ring.
        progress = math.floor(min(1.0, held / CHECK_WINDOW) * 4) / 4
        if c["kind"] == "quick" and progress != self.last_progress:
            yaw, pitch, _ = c["dots"][c["i"]]
            self.to_panel(f"dot {yaw:.3f} {pitch:.3f} capture {progress:.2f}")
            self.last_progress = progress
        if c["accept"] and held >= 0.3 and len(window) >= 10:
            sd, _ = spread([(p[2], p[3]) for p in window])
            if sd <= ACCEPT_SPREAD:
                self.capture(window)
            return
        if c["kind"] == "quick" and held >= CHECK_WINDOW and len(window) >= 20:
            sd, _ = spread([(p[2], p[3]) for p in window])
            if sd <= CHECK_SPREAD:
                self.capture(window)
            else:
                del run[:len(run) // 2]  # not steady enough yet: keep trying with the newer half

    def capture(self, window):
        svc = self.svc
        c = self.check
        yaw, pitch, rnd = c["dots"][c["i"]]
        samples = [p[1] for p in window]
        rec = {"time": time.time(), "check": c["kind"], "dot": c["i"], "round": rnd, "true": [yaw, pitch],
               "samples": len(samples), "own": c["own"]}
        ok = True
        if c["own"]:
            eyes = []
            for k in (0, 1):
                seen = [smp["src"]["own"]["eyes"][k] for smp in samples
                        if (smp["src"].get("own") or {}).get("eyes") and smp["src"]["own"]["eyes"][k]]
                eyes.append((statistics.median(e[0] for e in seen), statistics.median(e[1] for e in seen)) if seen else None)
            miss = [math.hypot(yaw - e[0], pitch - e[1]) if e else None for e in eyes]
            rec.update(eyes=eyes, miss=miss)
            t0, t1 = samples[0]["t"], samples[-1]["t"]
            if c["kind"] == "full" and svc.one_eye is None:
                # SteamVR's eyes at the dot too, for the fusion (finish): each one's median over
                # the steady samples, as its own calibration takes them.
                steady = steady_samples(samples)
                lr = []
                for name in ("left", "right"):
                    pts = [(smp["src"][name]["hy"], smp["src"][name]["hp"]) for smp in steady
                           if "hy" in (smp["src"].get(name) or {})]
                    lr.append((statistics.median(p[0] for p in pts), statistics.median(p[1] for p in pts))
                              if len(pts) >= 15 else None)
                if all(lr):
                    rec["steam"] = lr
                    if self.looked_away(rec):
                        self.captured(rec, False)
                        return
            if c["kind"] == "full":
                # ft-eyes checks the pupils held still: its answer takes the dot or not (point_done).
                # The ring shows it full meanwhile, so the click is seen to have landed.
                self.to_panel(f"dot {yaw:.3f} {pitch:.3f} capture 1.00")
                self.ask_eyes(f"calib-point {t0:.6f} {t1:.6f} {yaw:.4f} {pitch:.4f}", 3.0,
                              lambda reply: self.point_done(rec, miss, reply))
                return
            else:
                try:
                    svc.eyes_sock.sendto(f"click {t1:.6f} {yaw:.4f} {pitch:.4f}".encode(), EYES)
                except OSError as e:
                    rec["reply"], ok = f"our tracker isn't running ({e})", False
            if ok:
                svc.weights["own"].add(miss)
        else:
            why = {}
            one = svc.one_eye
            steady = steady_samples(samples, why=why, eye=one)
            rec["dropped"] = why
            reads = {}
            for name in ("action", "mmap1", "mmap2", "left", "right"):
                pts = [(smp["src"][name]["hy"], smp["src"][name]["hp"]) for smp in steady
                       if "hy" in (smp["src"].get(name) or {})]
                if len(pts) >= 15:
                    reads[name] = (statistics.median(p[0] for p in pts), statistics.median(p[1] for p in pts))
            if one is not None:
                # One eye is tracked alone (gazecal.tracked_eye, or One-eyed mode): the other's
                # reading isn't where you look, and set 2's average has it in, so mmap2 is that
                # eye's own (as ft-gazed sends it then).
                reads.pop(("left", "right")[1 - one], None)
                reads.pop("mmap2", None)
                if ("left", "right")[one] in reads:
                    reads["mmap2"] = reads[("left", "right")[one]]
            rec["reads"] = reads
            main = (("left", "right") if one is None else (("left", "right")[one],)) if svc.kind == "eyes" else (svc.source,)
            if not all(n in reads for n in main):
                ok = False
                rec["reply"] = f"only {len(steady)} of {len(samples)} samples had " + (
                    "both eyes" if one is None else f"your {('left', 'right')[one]} eye")
            elif c["kind"] == "full":
                for name, (hy, hp) in reads.items():
                    c["points"].setdefault(name, []).append((hy, hp, yaw - hy, pitch - hp))
                try:
                    with open(POINTS, "a") as f:
                        for name, (hy, hp) in reads.items():
                            f.write(json.dumps({"time": time.time(), "source": name, "hy": hy, "hp": hp,
                                                "off": [yaw - hy, pitch - hp], "layout": None, "how": "panel"}) + "\n")
                except OSError:
                    pass
            else:
                miss = []
                for name in main:
                    hy, hp = reads[name]
                    cy, cp = svc.correction(name, hy, hp)
                    miss.append(math.hypot(yaw - hy - cy, pitch - hp - cp))
                    svc.lives[name].add({"time": time.time(), "hy": hy, "hp": hp, "dy": yaw - hy, "dp": pitch - hp,
                                         "wy": 1.0, "wp": 1.0, "how": "check"}, svc.models[name], svc.mode)
                rec["miss"] = miss
                if svc.kind == "eyes" and len(miss) == 2:  # (one eye tracked: nothing to weigh)
                    svc.weights["steam"].add(miss)
                svc.dirty = True
        self.captured(rec, ok)

    def looked_away(self, rec):
        """A full calibration's dot for our tracker, where SteamVR saw both eyes: whether they say
        you looked away (LOOKED_AWAY past their usual offset in this calibration). The dot isn't
        taken then (ft-eyes isn't asked): one taken there teaches our tracker the wrong place.
        Past AWAY_GIVE_UP dots in a row turned down, it's SteamVR that's off: the check stops."""
        c = self.check
        (my, mp), (ty, tp) = Fusion.mean(*rec["steam"]), rec["true"]
        dy, dp = ty - my, tp - mp
        offs = c["steam_offsets"]
        if len(offs) >= AWAY_OFFSET_MIN:
            dy -= statistics.median(o[0] for o in offs)
            dp -= statistics.median(o[1] for o in offs)
        rec["away"] = round(math.hypot(dy, dp), 2)
        away = rec["away"] > LOOKED_AWAY and not c["away_off"]
        if away and c["i"] not in c["away_dots"] and len(c["away_dots"]) >= AWAY_GIVE_UP:
            c["away_off"], away = True, False
            log(f"full check: SteamVR's eyes {rec['away']:.0f} deg off at {AWAY_GIVE_UP + 1} dots in a row: "
                "taken as SteamVR being off, the looked-away check is off for this calibration")
        if not away:
            c["away_dots"] = []
            offs.append((ty - my, tp - mp))
            return False
        if c["i"] not in c["away_dots"]:
            c["away_dots"].append(c["i"])
        rec["reply"] = f"looked away ({rec['away']:.0f} deg by SteamVR)"
        return True

    def point_done(self, rec, miss, reply):
        """ft-eyes' answer to a full calibration dot's calib-point ("" without one)."""
        rec["reply"] = reply
        ok = reply.startswith("ok")
        if ok:
            self.svc.weights["own"].add(miss)
            if rec.get("steam"):
                self.check["fusion"].append((*Fusion.mean(*rec["steam"]), *rec["true"]))
        self.captured(rec, ok)

    def captured(self, rec, ok):
        """A capture is over: the dot is taken, tried again, or skipped."""
        c = self.check
        yaw, pitch, _ = c["dots"][c["i"]]
        if not ok:
            short, long, fit = reject_reason(rec.get("reply", "") if c["own"] else None, rec.get("dropped"))
            rec["reason"] = long
            c["reasons"][long] = c["reasons"].get(long, 0) + 1
            if fit:
                c["fit_reasons"].add(long)
        rec["accepted"] = ok
        self.log_check(rec)
        if not ok:
            c["tries"] += 1
            log(f"{c['kind']} check dot {c['i'] + 1}: not taken: {rec['reason']} ({rec.get('reply', '')})")
            full, big = c["kind"] == "full", c["kind"] != "quick"  # quick's panel holds only short notes
            if c["tries"] >= 2 or not full:
                self.note(f"Dot skipped: {long}" + (f" ({FIT_HINT})" if fit else "") if big else f"Skipped: {short}")
                self.skip()
            else:
                self.note(f"Not taken: {long}. Look at the dot and click again")
                self.to_panel(f"dot {yaw:.3f} {pitch:.3f} fail")
                c["run"], c["accept"], c["accept_at"] = [], False, None
                c["shown"] = time.monotonic()  # settle again, then retry
            return
        c["captured"] += 1
        c["tries"] = 0
        self.note("")
        self.to_panel(f"dot {yaw:.3f} {pitch:.3f} done")
        c["done_at"] = time.monotonic() + DONE_PAUSE

    def note(self, text):
        """The panel's warning line, over the instructions (empty: none). It stays until the
        next dot is taken, so a skipped dot's reason is still there at the one after it."""
        c = self.check
        if c.get("note") != text:
            c["note"] = text
            self.to_panel(f"note {text}".rstrip())

    def skip(self):
        c = self.check
        yaw, pitch, _ = c["dots"][c["i"]]
        c["skipped"] += 1
        c["tries"] = 0
        self.to_panel(f"dot {yaw:.3f} {pitch:.3f} fail")
        c["done_at"] = time.monotonic() + DONE_PAUSE

    def advance(self):
        c = self.check
        c["i"] += 1
        if c["i"] < len(c["dots"]):
            self.show_dot()
            return
        self.finish()

    def finish(self):
        svc = self.svc
        c = self.check
        kind = c["kind"]
        if kind in ("quick", "five"):
            if c["captured"]:
                log(f"{kind} check done ({c['captured']} of {len(c['dots'])} dots)")
                self.after_quick = [] if kind == "quick" else None
            self.close()
            return
        n = len(c["dots"])
        if c["captured"] < n * 2 / 3:
            reasons = c["reasons"]
            main = max(reasons, key=reasons.get) if reasons else None
            self.full_failed = main
            log(f"calibration failed: only {c['captured']} of {n} dots; the old one stays"
                + (f". Not taken: {', '.join(f'{r} ({k})' for r, k in reasons.items())}" if reasons else ""))
            self.to_panel(f"text Calibration failed: only {c['captured']} of {n} dots. Try again from Frametop Settings")
            if main:
                fit = main in c["fit_reasons"]
                self.note(f"Most dots: {main}" + (". Check headset fit on the Eye tracking page" if fit else ""))
            self.to_panel("dot 0 0 off")
            c["done_at"] = time.monotonic() + (8.0 if main else 3.0)  # time to read why
            c["closing"] = True
            return
        self.full_failed = None
        if c["own"]:
            def fitted(reply):
                log(f"calibration ({c['captured']} of {n} dots): our tracker says {reply or 'nothing'}")
                if reply.startswith("ok"):
                    self.fit_fusion(c["fusion"])
                    # ft-eyes saved it: what's held of its status says so now, not at its next
                    # reply, or need_full would take the stale "no calibration" and open a
                    # second full calibration at once.
                    own = svc.own if time.monotonic() - svc.own_at <= 5 else {}
                    svc.own = dict(own, calibration=dict(own.get("calibration") or {}, dots=c["captured"]))
                    svc.own_at = time.monotonic()
                    self.save_seating()
                self.close()

            self.to_panel("text Saving the calibration")
            c["done_at"] = None  # (tick would advance past the last dot again)
            c["fitting"] = True
            self.ask_eyes("calib-fit", 10.0, fitted)
            return
        else:
            mode = svc.mode if svc.mode != "none" else DEFAULT_MODEL
            for name, pts in c["points"].items():
                if name in svc.models and pts:
                    svc.models[name].fit(pts, mode)
            try:
                save_calibration(svc.models, mode, "panel", path=CALIBRATION)
            except (OSError, ft_store.StoreError) as e:   # one that doesn't read stays
                log(f"calibration ({c['captured']} of {n} dots): not saved: {e}")
                self.close()
                return
            svc.forget_lessons()  # a new calibration: the pointer's lessons start over on top of it
            svc.load_calibration()
            svc.refit()
            log(f"calibration ({c['captured']} of {n} dots): {mode}, saved")
        self.close()

    def fit_fusion(self, pts):
        """SteamVR's affine for ft-gazed's fusion, from its eyes at the dots ours took."""
        if len(pts) < Fusion.MIN:
            log(f"fusion: SteamVR saw both eyes at only {len(pts)} of the dots; {FUSION.name} stays as it was")
            return
        f = Fusion()
        f.fit(pts, {"how": "calibration", "made": time.strftime("%Y-%m-%d %H:%M:%S"), "wear": self.svc.steam.worn()})
        try:
            f.save(FUSION)
        except OSError as e:
            log(f"fusion: couldn't save {FUSION}: {e}")
            return
        self.svc.load_fusion()
        log(f"fusion: SteamVR's affine from {len(pts)} dots, {statistics.median(f.misses()):.2f} deg left at the "
            "median, saved")

    def close(self, why=None):
        if not self.check:
            return
        if why:
            log(f"{self.check['kind']} check closed: {why}")
        k = self.check.get("coach")
        if k and k["reading"]:
            r = k["reading"]
            log(f"fit coach, last reading: {r['state']} against the {r['against']}, terms "
                + ", ".join(f"{n} {v:+.1f}" for n, v in r["terms"].items()))
        if k and k["good"] and self.check["kind"] == "fit" and fitcoach.from_calibration(fitcoach.load_baseline()):
            log("fit coach: a good fit; your calibration's seating stays your saved fit")
        elif k and k["good"] and self.check["kind"] == "fit":
            try:
                fitcoach.save_baseline(fitcoach.make_baseline(k["good"], k["ipd"]))
                log(f"fit coach: a good fit, saved as yours ({fitcoach.BASELINE})")
            except OSError as e:
                log(f"fit coach: can't save the fit: {e}")
        self.drop_ask()
        self.to_panel("hide")
        self.to_helper("calpanel 0")
        if self.check["kind"] == "full" and self.screens_shown:
            reply = show_screens(self.screens_mode, self.screens_gen)
            if not reply.startswith("ok"):
                log(f"Frametop's screens after the calibration: {reply}")
            SCREENS_HIDDEN.unlink(missing_ok=True)
        self.screens_shown = None
        self.check = None

    def quit(self):
        c = self.check
        if not c or c.get("fitting"):
            return  # (fitting: ft-eyes has every dot; the panel closes once it answers)
        self.close("quit")
        if c["kind"] == "full" and self.calibrated() is False:
            # No calibration still: gaze mode can't work, so it goes off until it's turned on again.
            try:
                write_gaze(False)
            except OSError as e:
                log(f"can't write {CONF}: {e}")
            self.to_helper("gaze off")
            self.gaze_on = False
            log("gaze mode off: no calibration")

    def log_check(self, rec):
        try:
            with open(CHECK_LOG, "a") as f:
                f.write(json.dumps(rec) + "\n")
        except OSError:
            pass

    # --- From the service ---

    def run_pending(self):
        """A check asked for while the service idled: once the tracker sends (and our tracker has
        said whether it's calibrated), or WAKE_SETTLE after waking, when its error is the real one."""
        svc = self.svc
        words, _ = self.pending
        # The fit check needs the tracker sending, as start_fit does, not a gaze: our tracker sends
        # none before its first calibration.
        ready = (time.monotonic() - self.sample_at < 2 if words[0] == "fitcheck" else self.can_run()) \
            and (svc.kind != "own" or self.calibrated() is not None)
        if not ready and svc.waking():
            return
        self.pending = None
        reply = self.command(words, queue=False)
        if reply != "ok":
            log(f"{words[0]}, asked for while idle: {reply.removeprefix('error ')}")

    def command(self, words, queue=True):
        """quickcal, calibrate, fitcheck, fivecheck, calaccept, calquit -> a reply."""
        cmd = words[0]
        if cmd in ("quickcal", "calibrate", "fitcheck", "fivecheck") and queue and self.svc.waking() and not self.check:
            # The tracker isn't running (or only just started): wake it, and do this once it sends.
            self.pending = (words, time.monotonic())
            self.svc.update_awake()
            return "ok waking the eye tracker first"
        if cmd == "quickcal":
            return self.start("full" if self.calibrated() is False else "quick", "asked for")
        if cmd == "calibrate":
            return self.start("full", "asked for")
        if cmd == "fitcheck":
            return self.start("fit", "asked for")
        if cmd == "fivecheck":
            return self.start("five", "asked for")
        if cmd == "calaccept":
            if self.check and self.check["kind"] == "fit":
                self.check["fit"].toggle_guide(time.monotonic())
            elif self.check and (not self.asking or self.puton_holds(self.check)):
                # (asking: this dot's click landed already; the put-on check's asks are the coach's)
                if not self.check["accept"]:
                    self.check["accept_at"] = time.monotonic()
                self.check["accept"] = True
            return "ok"
        if cmd == "calquit":
            self.quit()
            return "ok"
        if cmd == "recheck" and len(words) == 2:
            self.auto_quick(f"a click was corrected {words[1]} deg")
            return "ok"
        return "error unknown command"

    def after_lesson(self, rec):
        if self.after_quick is None or "refused" in rec or rec.get("how") == "glance":
            return   # (a glance is within the helper's 8 degrees by its gate: no sign of the check's miss)
        self.after_quick.append(rec.get("lesson_deg", 0.0))
        if len(self.after_quick) < FIVE_COUNT:
            return
        off = self.after_quick
        self.after_quick = None
        if all(d > FIVE_LIMIT for d in off):
            log(f"the {FIVE_COUNT} lessons after the quick check were {', '.join(f'{d:.1f}' for d in off)} deg off")
            if self.gaze_on and self.can_run() and not self.check:
                self.start("five", "the quick check didn't fix it")

    def button_tick(self):
        """The headset button is read only while a check's panel is up: one press clicks (calaccept),
        three quick presses close it (calquit), for someone with controllers only, whose presses the
        panel can't take."""
        if not self.check:
            self.button.stop()
            return
        self.button.start()
        gesture = self.button.gesture()
        if gesture == "close":
            log("three presses of the headset button: closing the panel")
            self.quit()
        elif gesture == "click":
            log("headset button: a click")
            self.command(["calaccept"])

    def tick(self):
        self.button_tick()
        c = self.check
        now = time.monotonic()
        if not c:
            self.pill_tick(now)
            return
        if c["kind"] == "fit":
            # Not closed when the eyes go: adjusting the headset loses them.
            if now - c["started"] > FIT_TIMEOUT:
                self.close("timed out")
            else:
                self.fit_tick(now)
            return
        if c.get("puton"):
            self.puton_tick(now)
            c = self.check
            if not c:
                return
        if self.asking:
            # ft-eyes has a dot's look or the fit: wait for its answer, at most to the deadline.
            if now >= self.asking[1]:
                done = self.asking[2]
                self.drop_ask()
                done("")
            return
        if c["done_at"] and now >= c["done_at"]:
            if c.get("closing"):
                self.close()
            else:
                self.advance()
            return
        if not self.eyes_seen(PUTON_GONE if self.puton_holds(c) else EYES_GONE):
            self.close("the headset came off")
            # ...so the eyes coming back are the headset going on (DON_DELAY), even before
            # AWAY_MIN: that re-arms a full calibration that closed so.
            self.away, self.back_since = True, None
            return
        if c["done_at"]:
            return
        if c["accept"] and c["accept_at"] and now - c["accept_at"] > ACCEPT_WAIT:
            # Clicked, but no capture yet (see on_sample): say what it's waiting for.
            big = c["kind"] != "quick"
            if now - c.get("gaze_at", 0.0) > 0.5:
                self.note("Waiting: the eye tracker isn't sending a gaze" if big else "Waiting: no gaze")
            else:
                self.note("Waiting for your gaze to hold still on the dot" if big else "Hold your look still")
        if c["kind"] == "quick" and now - c["started"] > QUICK_TIMEOUT and not self.puton_holds(c):
            self.close("ignored")
        elif c["kind"] != "quick" and now - c["shown"] > CLICK_IDLE:
            self.close(f"no click on dot {c['i'] + 1} for {CLICK_IDLE:.0f} s")

    def periodic(self):
        svc = self.svc
        now = time.monotonic()
        if not self.panel_proc and now >= self.panel_restart_at:
            self.pill.close(now)   # (a new panel shows nothing: the pill opens again from the start)
            self.start_panel()
        self.to_helper("gaze ? headset")
        if now - self.gaze_heard > 5:
            self.gaze_on = self.headset = None  # the helper isn't answering
        if self.pending:
            self.run_pending()
        if self.check:
            self.to_helper("calpanel 1")
        if not self.eyes_seen(AWAY_MIN):
            self.away, self.back_since = True, None
        elif self.back_since is not None and not self.eyes_seen():
            self.back_since = None  # gone again before DON_DELAY
        elif self.back_since is not None and now - self.back_since >= DON_DELAY:
            self.away, self.back_since = False, None
            if not self.check:
                # A calibration that closed unfinished opens again. Not one still open: gaze mode
                # coming on wakes our tracker, so its eyes come back just as the calibration
                # opens, and re-arming then opened a second one when the first ended.
                self.full_armed = True
            self.went_on(now)
        if svc.kind == "own" and now - svc.own_at < 5:
            reseat = any(e.get("reseat") for e in (svc.own.get("eyes") or {}).values())
            if not reseat:
                self.reseat_seen = False
            elif not self.reseat_seen and self.can_run():
                self.reseat_seen = True
                if not self.pill_first():   # (else the put-on pill and the clicks have it)
                    self.auto_quick("our tracker asked for a click")
        self.need_full("gaze mode is on without a calibration")

    def status(self):
        c = self.check
        st = {"check": None, "gaze_mode": self.gaze_on, "headset_worn": self.headset, "pending": self.pending[0][0]
              if self.pending else None, "calibrated": self.calibrated(), "eyes": self.eyes_seen(),
              "problem": self.problem(),
              "panel": self.panel_proc is not None,
              "last_quick_s": round(time.monotonic() - self.last_quick) if self.last_quick else None,
              "fit_watch": self.watch[1], "fit_pill": self.pill.said[0] if self.pill.said else None,
              "puton_pill": self.puton[0].shown[0] if self.puton and self.puton[0].shown else None}
        if c:
            st["check"] = {"kind": c["kind"], "dot": c["i"] + 1, "dots": len(c["dots"]), "captured": c["captured"],
                           "skipped": c["skipped"], "reason": c["reason"]}
            if c.get("puton"):
                st["check"]["puton"] = c["puton"]["state"]
        return st

    def stop(self):
        self.close("the gaze service is stopping")
        self.button.stop()
        self.stop_panel()
