#!/usr/bin/env python3
"""camsync: are the headset's upper cameras in step with the side ones, what knocked them out,
and the way back.

XRService runs the four tracking cameras together: the upper pair takes its frames at the same
moments as the side pair, and ft-hands tracks with all four. Whenever XRService closes and opens
its cameras while it runs, the upper pair may come back out of step for good ("Set upper camera
driver not in-sync" in its log, then "No group write applied prior to this frame on cam:2" eighty
times a second): ft-hands then tracks with the side pair alone, and a hand near the top or the
edge of the view gets lost.

What closes and opens them, in the logs of 2026-12-07 and 08: the colour cameras changing hands.
Another app takes them ("External camera ownership requested") or gives them back ("released"),
as Arcturus Vision Camera's Camera Control does each time the headset's IR lights turn on or
off in a dim room (its automatic switch between colour and black-and-white Room View). The
colour module plugged in or out does the same.

A new XRService starts its cameras in step, so the way back is the one handsrate.py's --now
takes: stop XRService and SteamVR starts another (about 15 s without head tracking; with the
headset off, when it is next worn). resync() does that with hand tracking stopped meanwhile, and
starts it again only once the new cameras have settled: in those logs every restart with no
ft-camd attached came back in step (7 of 7), and 8 of 23 with one.

  python3 hands/camsync.py [--json] [--log FILE]   # the state now, and the last restarts
  hands/ft-camwatch --resync                       # the way back (refuses while the headset is worn)

The watcher takes that way by itself: once the headset has been off for a while, and while it is
worn too (CAMWATCH_RESYNC_WORN=0: not then), as soon as the pair has settled out of step. The
wearer is told first and given CAMWATCH_RESYNC_WARN_S to read it, and it holds off while a game
runs (decide() below).

On the host, system Python, standard library only. ft-camwatch follows the log with SyncState
and decides with decide() here.
"""
import json
import os
import re
import sys
import time

HERE = os.path.dirname(os.path.realpath(__file__))
sys.path.insert(0, HERE)
import camcheck  # noqa: E402

KEYS = ("upper camera driver", "ExternalCameraOwnership", "Closing tracking camera", "XRService logging to",
        "Exiting XRService")
STAMP = re.compile(r"^\w{3} (\w{3}) (\d{2}) (\d{4}) (\d{2}):(\d{2}):(\d{2})\.(\d+) \w+: ?(.*)$")
MONTHS = {m: i + 1 for i, m in enumerate("Jan Feb Mar Apr May Jun Jul Aug Sep Oct Nov Dec".split())}
OWNER_S = 2.0       # an ownership line this soon before the cameras close is what closed them
SAME_S = 3.0        # a second close this soon after one, with nothing streamed between, is the same restart
SETTLE_S = 5.0      # a state counts once it has held this long: a start flips between the two for a second
                    # or so, and an out-of-step pair says "in-sync" for 25 ms each time the cameras wake
SETTLE_OUT_S = 1.5  # ... but out of step is believed sooner, so the wearer is told sooner (user, 2026-12-08: the
                    # warning "showed up late", 8 s after the cameras restarted): a pair that comes back says
                    # "in-sync" within 0.35 s of "not in-sync" (every recovery in the logs of 2026-12-08), while
                    # one that says "in-sync" first can still fall out 2.3 s later
QUIET_S = 10.0      # resync starts hand tracking once the cameras have been left alone this long (Camera
                    # Control asks for the colour cameras about 6 s after XRService starts)
SETTLE_WAIT = 40.0  # ... and gives up waiting for that after this long
KEEP = 50           # restarts remembered
CAMERA_CONTROL = "CameraControl"   # Arcturus Vision Camera's helper (comm; 13 characters, under the 15)

CAUSES = {"start": "XRService started",
          "taken": "another app took the colour cameras",
          "returned": "another app gave the colour cameras back",
          "other": "XRService restarted its cameras (the colour module plugged in or out, or the headset woke)"}
OUT_TITLE = "Hand tracking: upper cameras out of step"
OUT_TEXT = ("The headset's upper cameras fell out of step with the side ones when SteamVR restarted them (%s), so "
            "hands are tracked with the side cameras alone and get lost near the edge of the view. Resync them "
            "from Frametop Settings' Hands page (about 15 s without head tracking), or take the headset off for "
            "a minute.")
WORN_TITLE = "Hand tracking: resyncing the upper cameras"
WORN_TEXT = ("The headset's upper cameras fell out of step with the side ones when SteamVR restarted them (%s), so "
             "hands get lost near the edge of the view. Repairing it in a few seconds: the view will stop "
             "following your head for about 15 seconds. Frametop Settings' Hands page turns this off.")
# The same, in the wearer's view (ft-screens' "notice": screens/vrnotice.cpp), since a popup on a desktop
# screen is easy to miss in the headset (user, 2026-12-08: "Where was I supposed to see the warning? I did
# not see it."): (title, detail), within noticeart.h's 60 and 110 bytes.
VIEW_OUT = ("Tracking cameras out of step",
            "Hands can get lost at the edge of your view. Frametop Settings' Hands page repairs it")
VIEW_WARN = ("Tracking cameras out of step",
             "Repairing in %d s: your view will stop following your head for about 15 s")
VIEW_REPAIRING = ("Repairing the tracking cameras", "Head tracking comes back in about 15 s")
VIEW_DONE = ("Tracking cameras back in step", "")
VIEW_FAILED = ("Tracking cameras still out of step", "Frametop Settings' Hands page has what to try next")
VIEW_OUT_S, VIEW_REPAIRING_S, VIEW_DONE_S, VIEW_FAILED_S = 12, 45, 6, 12
VIEW_WARN_EXTRA_S = 5    # the warning stays until the repair's own notice replaces it (the watcher's next look)
DEFAULTS = {"CAMWATCH_RESYNC": "1", "CAMWATCH_RESYNC_IDLE_S": "20", "CAMWATCH_RESYNC_COOLDOWN_MIN": "5",
            "CAMWATCH_RESYNC_WORN": "1", "CAMWATCH_RESYNC_WARN_S": "5"}


def stamp(line):
    """(seconds since the epoch, text) of an XRService log line, or None."""
    m = STAMP.match(line)
    if not m:
        return None
    mon, day, year, hh, mm, ss, frac, text = m.groups()
    if mon not in MONTHS:
        return None
    t = time.mktime((int(year), MONTHS[mon], int(day), int(hh), int(mm), int(ss), 0, 0, -1))
    return t + float("0." + frac), text


def clock(t):
    return time.strftime("%H:%M:%S", time.localtime(t)) if t else "?"


class SyncState:
    """An XRService log's camera restarts and how the upper pair came back from each, read line
    by line (feed), so the watcher can follow the log as it grows."""

    def __init__(self):
        self.instance = 0.0     # the "XRService logging to" line's time
        self.exited = False
        self.owner = None       # (time, "taken" | "returned"): the last ownership line
        self.restarts = []      # [{"at", "cause", "sync": "" | "in" | "out", "sync_at"}], oldest first
        self.lines = 0

    def _restart(self, t, cause):
        self.restarts = (self.restarts + [{"at": t, "cause": cause, "sync": "", "sync_at": 0.0}])[-KEEP:]

    def feed(self, raw):
        self.lines += 1
        if not any(k in raw for k in KEYS):
            return
        got = stamp(camcheck.ANSI.sub("", raw).rstrip("\n"))
        if not got:
            return
        t, text = got
        if "XRService logging to" in text:
            lines = self.lines
            self.__init__()
            self.instance, self.lines = t, lines
        elif "Exiting XRService" in text:
            self.exited = True
        elif "ExternalCameraOwnership" in text:
            if "requested" in text:
                self.owner = (t, "taken")
            elif "released" in text:
                self.owner = (t, "returned")
        elif "Closing tracking camera interfaces" in text:
            last = self.restarts[-1] if self.restarts else None
            if last and not last["sync"] and t - last["at"] <= SAME_S:
                return
            owned = self.owner and 0 <= t - self.owner[0] <= OWNER_S
            self._restart(t, self.owner[1] if owned else "other")
        elif "Set upper camera driver" in text:
            if not self.restarts:
                self._restart(self.instance or t, "start")
            self.restarts[-1].update(sync="out" if "not in-sync" in text else "in", sync_at=t)

    def feed_text(self, text):
        for line in text.splitlines():
            self.feed(line)
        return self

    def verdict(self, now=None):
        """{"state", "text", "id", "at", "cause"}: state is "in", "out", "settling" (the cameras
        started under SETTLE_S ago, or fell out of step under SETTLE_OUT_S ago) or "unknown". id names the restart the state came from, for
        once-per-restart decisions; cause is one of CAUSES' keys."""
        now = time.time() if now is None else now
        out = {"state": "unknown", "text": "", "id": "", "at": 0.0, "cause": ""}
        if self.exited:
            return dict(out, text="XRService isn't running (SteamVR starts it when the headset is next worn, "
                        "or as it starts itself)")
        if not self.restarts:
            return dict(out, text="the cameras haven't started yet in this log")
        r = self.restarts[-1]
        out.update(id="%d@%d" % (self.instance, r["at"]), at=r["at"], cause=r["cause"])
        if not r["sync"]:
            return dict(out, text="the cameras restarted at %s and haven't streamed since (the headset is off?)"
                        % clock(r["at"]))
        if now - r["sync_at"] < (SETTLE_OUT_S if r["sync"] == "out" else SETTLE_S):
            return dict(out, state="settling", text="the cameras are starting")
        if r["sync"] == "in":
            return dict(out, state="in", text="upper cameras in step with the side ones")
        return dict(out, state="out", text="upper cameras out of step with the side ones since %s (%s)"
                    % (clock(r["at"]), CAUSES[r["cause"]]))

    def quiet(self, now=None):
        """Seconds since the cameras last restarted or changed state (0 with nothing to go by)."""
        now = time.time() if now is None else now
        if not self.restarts:
            return 0.0
        r = self.restarts[-1]
        return max(0.0, now - max(r["at"], r["sync_at"]))

    def history(self):
        """The restarts that streamed: [{"at", "cause", "sync"}], oldest first."""
        return [{"at": r["at"], "cause": r["cause"], "sync": r["sync"]} for r in self.restarts if r["sync"]]


def read_log(path):
    st = SyncState()
    with open(path, "r", errors="replace") as f:
        for line in f:
            st.feed(line)
    return st


def camera_control_runs(proc="/proc"):
    """Whether Arcturus Vision Camera's Camera Control runs: the app that takes and gives back the
    colour cameras as the IR lights turn on and off (read-only: its name in /proc)."""
    try:
        pids = [p for p in os.listdir(proc) if p.isdigit()]
    except OSError:
        return False
    for pid in pids:
        try:
            with open(os.path.join(proc, pid, "comm")) as f:
                if f.read().strip() == CAMERA_CONTROL:
                    return True
        except OSError:
            pass
    return False


def cause_text(cause, camera_control=False):
    text = CAUSES.get(cause, CAUSES["other"])
    if camera_control and cause in ("taken", "returned"):
        text += ": Camera Control, switching Room View between colour and black and white"
    return text


# ------------------------------------------------------------------------------------------
# The watcher's decision (pure: tests feed it made-up states)

def new_memory():
    return {"seen": "", "notified": [], "tried": {}, "last": 0.0, "idle_since": None, "why": "", "warned": {}}


def decide(now, verdict, env, mem, conf):
    """What the watcher does about the upper pair now. verdict: SyncState.verdict()'s; env:
    {"steamvr", "worn", "camd", "camera_control", "vr_apps", "head_lost"}; mem: new_memory(), updated in place.
    Returns [("log", text) | ("notify-sync", cause text) | ("notify-resync", cause text) |
    ("view", (seconds, title, detail) or None: a notice in the wearer's view, or the one showing taken away) |
    ("resync", id)]: each restart's outcome is logged once (with whether ft-camd ran, as it is
    when the watcher first sees it), an out-of-step pair is told once, and resynced once, at most
    every CAMWATCH_RESYNC_COOLDOWN_MIN: while the headset has been off for CAMWATCH_RESYNC_IDLE_S,
    or on the wearer's head (unless CAMWATCH_RESYNC_WORN=0), CAMWATCH_RESYNC_WARN_S after telling
    them that head tracking is about to stop for a while ("notify-resync", and in their view whatever
    CAMWATCH_NOTIFY says: nobody loses head tracking unwarned), and not while a game runs (it would lose
    its head for 15 s). A wearer whose head tracking is gone already (env "head_lost": SteamVR fell back to
    its dummy universe when the cameras restarted, and their screens are out of view) has nothing to be
    warned of, and waiting only keeps them in the dark: the resync starts at once (user, 2026-12-08: "the
    screens went black ... basically immediately, when the Arcturus module switched. And so the pill only
    really showed after")."""
    acts = []
    state, rid = verdict["state"], verdict["id"]
    if state not in ("in", "out"):
        mem.update(idle_since=None, why="")
        return acts
    why_text = cause_text(verdict["cause"], env.get("camera_control"))
    if mem["seen"] != rid:
        mem.update(seen=rid, why="")
        acts.append(("log", "cameras restarted %s (%s): upper pair %s; ft-camd %s" % (
            clock(verdict["at"]), why_text, "in step" if state == "in" else "OUT OF STEP",
            "running" if env.get("camd") else "not running")))
    if state == "in":
        mem.update(idle_since=None, why="")
        return acts
    worn = bool(env.get("worn"))
    if worn:
        mem["idle_since"] = None
    elif mem["idle_since"] is None:
        mem["idle_since"] = now
    idle_s = number(conf, "CAMWATCH_RESYNC_IDLE_S")
    cooldown = number(conf, "CAMWATCH_RESYNC_COOLDOWN_MIN") * 60
    warn_s = number(conf, "CAMWATCH_RESYNC_WARN_S")
    tell = conf.get("CAMWATCH_NOTIFY", "1") != "0"
    warned = mem["warned"].get(rid)
    lost = worn and bool(env.get("head_lost"))
    go = warning = False
    if conf.get("CAMWATCH_RESYNC", DEFAULTS["CAMWATCH_RESYNC"]) == "0":
        why = "no automatic resync (CAMWATCH_RESYNC=0)"
    elif rid in mem["tried"]:
        why = "resynced once for this restart already"
    elif mem["last"] and now - mem["last"] < cooldown:
        why = "no resync: the last one was %d min ago (cooldown %d min)" % ((now - mem["last"]) // 60,
                                                                           cooldown // 60)
    elif not env.get("steamvr"):
        why = "no resync: SteamVR isn't running"
    elif worn and conf.get("CAMWATCH_RESYNC_WORN", DEFAULTS["CAMWATCH_RESYNC_WORN"]) == "0":
        why = ("no resync while the headset is worn (CAMWATCH_RESYNC_WORN=0; hands/ft-camwatch --resync "
               "--worn-ok does it anyway)")
    elif worn and env.get("vr_apps"):
        why = "no resync while a VR app runs (%s)" % ", ".join(env["vr_apps"])
    elif not worn and now - mem["idle_since"] < idle_s:
        why = "waiting for the headset to stay off for %d s" % idle_s
    elif worn and not lost and (warned is None or now - warned < warn_s):
        warning = True
        why = "resyncing in %d s (the headset is worn: the wearer is told first)" % warn_s
    else:
        go = True
        why = "resyncing the cameras (the headset is %s)" % (
            "worn and its head tracking is gone already: no wait" if lost
            else "worn: about 15 s without head tracking" if worn else "off")
    if not warning and not go:
        if mem["warned"]:
            acts.append(("view", None))   # no repair after all: "Repairing in 5 s" isn't left in view
        mem["warned"] = {}    # put on again, or the game over: they are told again first
    if (warning and warned is None) or (go and lost and warned is None):
        if rid not in mem["notified"]:
            mem["notified"] = (mem["notified"] + [rid])[-20:]
        if tell:              # whatever they were told before: the view is about to stop following
            acts.append(("notify-resync", why_text))
        if warning:           # (a resync says in their view that it runs: the watcher's resync())
            mem["warned"] = {rid: now}
            acts.append(("view", (warn_s + VIEW_WARN_EXTRA_S, VIEW_WARN[0], VIEW_WARN[1] % warn_s)))
    elif rid not in mem["notified"]:
        mem["notified"] = (mem["notified"] + [rid])[-20:]
        if tell:
            acts.append(("notify-sync", why_text))
            if worn:
                acts.append(("view", (VIEW_OUT_S,) + VIEW_OUT))
    if go:
        mem["tried"] = dict(list(mem["tried"].items())[-19:], **{rid: now})
        mem.update(last=now, why=why, warned={})
        return acts + [("log", why), ("resync", rid)]
    if why != mem["why"]:
        mem["why"] = why
        acts.append(("log", why))
    return acts


def number(conf, key):
    try:
        return float(conf.get(key, DEFAULTS[key]))
    except (TypeError, ValueError):
        return float(DEFAULTS[key])


# ------------------------------------------------------------------------------------------
# The way back

def wait_settled(read, host, settle=SETTLE_WAIT, quiet=QUIET_S, step=1.0, now=time.time):
    """Wait until the new XRService's cameras are in step and have been left alone for QUIET
    seconds. READ() gives the log's SyncState. The last verdict (its state "in" on success)."""
    verdict = {"state": "unknown", "text": "the cameras haven't started yet"}
    for _ in range(int(settle / step)):
        host.wait(step)
        st = read()
        if st is None:
            continue
        verdict = st.verdict(now())
        if verdict["state"] == "in" and st.quiet(now()) >= quiet:
            break
    return verdict


def resync(host, read, rate, conf_path=None):
    """Bring the upper cameras back in step: stop hand tracking, stop XRService so SteamVR starts
    a new one, wait for its cameras to settle, and start hand tracking again (on every way out).
    HOST is handsrate's Host, RATE the handsrate module, READ() the running log's SyncState
    (tests pass doubles, and a CONF_PATH). (ok, text): ok is True in step, None when SteamVR starts XRService later
    (the headset is off), False otherwise."""
    conf_path = conf_path or rate.CONF_PATH
    old = host.xrservice()
    if not old:
        return None, "SteamVR's tracking isn't running: its cameras start in step when it next does."
    running, problem = host.running_tracking()
    if problem:
        return False, "Hand tracking couldn't be queried (%s): nothing was changed." % problem
    was = rate.tracking_wanted(host, conf_path) if running else None
    if running:
        problem = host.stop_tracking(running)
        if problem:
            return False, "Hand tracking couldn't be stopped (%s): nothing was changed." % problem
    pending, restarted = running, None
    try:
        try:
            restarted, _said = rate.restart_tracking(host, old=old)
        except rate.RateError as e:
            return False, str(e)
        verdict = wait_settled(read, host) if restarted else None
        if running:
            both = rate.CAMD_UNIT in running and rate.HANDS_UNIT in running
            _why, problem = rate.start_again(host, running, was, conf_path, ring=bool(restarted) and both)
            pending = ()
            if problem:
                return False, "The cameras restarted, but hand tracking couldn't be started (%s)." % problem
        if not restarted:
            return None, ("SteamVR starts head tracking again when the headset is next worn, and its cameras "
                          "start in step then.")
        if verdict["state"] == "in":
            return True, "The upper cameras are in step with the side ones again."
        return False, "The cameras restarted, but: %s." % verdict["text"]
    finally:
        if pending:
            rate.start_again(host, pending, was, conf_path)


def status(log=None, now=None):
    path = log or camcheck.newest_log()
    if not path or not os.path.exists(path):
        return {"state": "unknown", "text": "no XRService log", "log": path or "", "restarts": [],
                "camera_control": camera_control_runs()}
    st = read_log(path)
    out = st.verdict(now)
    control = camera_control_runs()
    out.update(log=path, restarts=st.history()[-10:], camera_control=control,
               cause_text=cause_text(out["cause"], control) if out["cause"] else "")
    return out


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    log = argv[argv.index("--log") + 1] if "--log" in argv and argv.index("--log") + 1 < len(argv) else None
    if any(a not in ("--json", "--log", log) for a in argv):
        print("usage: camsync.py [--json] [--log FILE]", file=sys.stderr)
        return 2
    st = status(log)
    if "--json" in argv:
        print(json.dumps(st))
        return 0
    print(st["text"])
    for r in st["restarts"]:
        print("  %s  %-12s %s" % (clock(r["at"]), "in step" if r["sync"] == "in" else "out of step",
                                cause_text(r["cause"], st["camera_control"])))
    if st["camera_control"]:
        print("Camera Control is running: its automatic switch between colour and black-and-white Room View "
              "takes and gives back the colour cameras as the IR lights turn on and off, and each time "
              "restarts the tracking cameras.")
    if st["state"] == "out":
        print("The way back: hands/ft-camwatch --resync (about 15 s without head tracking).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
