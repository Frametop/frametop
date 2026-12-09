#!/usr/bin/env python3
"""handsrate: Smoother hands mode, hand tracking at 60 frames a second, as one switch (Frametop
Settings' Hands page). On by default: the install turns it on once (`default`), and after that it
stays as the switch leaves it.

SteamVR runs the tracking cameras at 60 Hz with every other frame dark: the dark frames show the
controllers' lights, and ft-hands gets the 30 bright ones, tracking a fast hand at 30 Hz and a
slow one at 15. On, three settings change together:

  - XRService runs the side cameras (slam_left and slam_right, the ones hand tracking leans on)
    at 90 Hz, two bright frames to each dark one: 60 bright and 30 dark a second, while the upper
    pair stays at 30 and 30. That's slamFrameFPSMode 3 alone in
    captureSessionSettings.trackingCameras of SteamVR's XRServiceSettings.json, with streamingMode
    left to SteamVR (its 4, controller frames on; the file's other keys are kept;
    hands/tools/slam-rate.py has the measured modes). The controllers keep tracking (worn,
    2026-12-09). Until then the switch also wrote streamingMode 0, which drops the dark frames
    and the controllers with them, for no measurable gain: ft-hands tracked 57.9 to 59.3 sets a
    second at 19 to 21 ms either way (LEGACY: status calls it on and says so; on or off rewrites it).
  - ft-hands tracks every camera set with a hand in view: HANDS_MAX_HZ=60 and HANDS_FULL_RATE=1
    in ~/.config/frametop.conf.

Off takes the two camera keys out again (SteamVR's own mode) and writes ft-hands' defaults,
HANDS_MAX_HZ=30 and HANDS_FULL_RATE=0.

XRService and ft-hands read these as they start. --now stops ft-hands and ft-camd if they run,
stops XRService so SteamVR starts a new one, and starts ft-camd and ft-hands again once it is back
(waiting for ft-camd's ring before starting ft-hands so neither sits in systemd's RestartSec=5
backoff while XRService restarts): head tracking drops for about 15 seconds (SteamVR waits that
long without tracking before it starts XRService again), and with the headset off SteamVR starts
it when the headset is next worn. Hand tracking is stopped for 17 to 42 seconds then, so before
starting it again --now looks whether it should still run (stays_stopped: SteamVR stopped, the
desktop closed with HANDS_MODE=frametop, or the mode went to off meanwhile), and tells the input
relay once it has, which stops it again when Frametop was paused for a VR game meanwhile
(input/ft-pause enforce). An error or a signal on the way starts it again too. The new XRService tracks in a new world, turned from the old
one, so ft-screens moves what you had open with it (screens/universefix.h). Without --now the
cameras change when SteamVR next starts. SteamVR gives up on an XRService that stops more than
five times in a minute, so Frametop Settings holds the switch for a while after each use.

The settings file is SteamVR's: this reads it without leaving anything next to it, writes it by a
temp file and a rename, and never writes over one that doesn't read. The mode numbers and
XRService's command line are the SteamOS image's (measured on 0.5.9): scripts/update-check.py
checks, with the switch on, that the side cameras still give 60 bright frames a second and the
dark ones are still there (camera_rates here reads them from ft-camd's status lines).

Known: with no dark frames (LEGACY, 2026-11-23), changing Room View between colour and black and
white restarted the cameras out of step, and head tracking fell to 3DoF until SteamVR restarted
XRService, about 15 s later. With the dark frames kept (2026-12-09) the switches were clean. In
this mode XRService logs "Frame type mismatch ... replaced with a dummy frame" for each upper
camera 30 times a second, on the side pair's extra frames: about 30 MB of log an hour.

  python3 hands/handsrate.py status [--json]   # on or off, and what doesn't match
  python3 hands/handsrate.py on|off [--now]    # write the three settings, and apply them now
                                               # (exit 1: not written, or not applied; it says which)
  python3 hands/handsrate.py default           # on, unless it was chosen before (install.sh)

The default (user, 2026-12-09): `default` turns it on, without --now, unless CHOSEN_PATH says it
was chosen before. `on` and `off` write that file, and so does `default`, so a later install
leaves the choice alone; uninstall.sh takes it out with the mode, so a new install turns it on
again. A camera mode set outside the switch (hands/tools/slam-rate.py) is left as it is.

On the host, system Python, standard library only (the settings app runs it through
distrobox-host-exec and imports it to read the state; uninstall.sh runs `off`).
"""
import json
import os
import re
import signal
import struct
import sys
import time

HERE = os.path.dirname(os.path.realpath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "conf"))
sys.path.insert(0, HERE)
import ft_conf  # noqa: E402  (frametop.conf's grammar, docs/config.md)
import ft_store  # noqa: E402  (write_json: a temp file, fsync and a rename)
import handsmode  # noqa: E402  (the units' names, and systemctl --user on the user manager's bus)

XR_PATH = os.path.expanduser("~/.config/openvr/config/cv/xrservice/XRServiceSettings.json")
CONF_PATH = handsmode.CONF_PATH
SECTION, CAMERAS = "captureSessionSettings", "trackingCameras"
KEYS = ("streamingMode", "slamFrameFPSMode")       # what the switch owns in trackingCameras
HIGH = {"slamFrameFPSMode": 3}                      # side pair 60 bright + 30 dark, uppers 30 + 30
LEGACY = {"streamingMode": 0, "slamFrameFPSMode": 3}  # the switch before 2026-12-09: no dark frames
CONF_ON = {"HANDS_MAX_HZ": "60", "HANDS_FULL_RATE": "1"}
CONF_OFF = {"HANDS_MAX_HZ": "30", "HANDS_FULL_RATE": "0"}  # ft-hands' defaults
TRACKING_UNITS = handsmode.TRACKING
FT_PAUSE = os.path.join(os.path.dirname(HERE), "input", "ft-pause")
CAMD_UNIT = TRACKING_UNITS[0]
HANDS_UNIT = TRACKING_UNITS[1]
# By its command line, as scripts/update-check.py finds it: XRService renames its main thread.
XRSERVICE = "^(/[^ ]*/)?XRService( |$)"
WARNING = ("Switching it restarts head tracking and hand tracking: for about 15 seconds the view only "
           "turns with your head, and if your screens aren't in front of you afterwards, open the Steam "
           "dashboard. The controllers keep tracking.")
# How long --now waits for SteamVR's new XRService: its own timer is 15 s (16.5 s from the stop,
# worn 2026-11-23). Frametop Settings gives the whole switch twice this.
RESTART_WAIT = 30.0
# How long --now waits for ft-camd to publish a live cam-ring before starting ft-hands:
# camstart_attach waits up to 10 s for XRService's 4 cameras (hands/camd/camstart.h), and ft-hands
# exits 1 into RestartSec=5 if the ring isn't alive when it starts (hands/track/main.cpp).
CAMD_WAIT = 12.0
NAME = "Smoother hands mode"   # what Frametop Settings calls the switch
# Written once the mode was chosen (or set by default): `default` leaves it as it is then.
CHOSEN_PATH = os.path.expanduser("~/.local/state/frametop/hands/smoother-chosen")
RING_MAGIC = b"FHRING01"
RING_VERSION = 1
RING_STALE_NS = 1_000_000_000


class RateError(RuntimeError):
    """The switch couldn't be read, written or applied; its text says which, for the user."""


def read_settings(path=XR_PATH):
    """XRService's settings: {} when there's no file or an empty one. RateError when it isn't JSON
    or isn't shaped as this edits it. Reads only: nothing is left next to SteamVR's file."""
    try:
        with open(path, encoding="utf-8") as f:
            text = f.read()
        data = json.loads(text) if text.strip() else {}
    except FileNotFoundError:
        return {}
    except (OSError, ValueError) as e:
        raise RateError(f"{path} doesn't read ({e})") from None
    section = data.get(SECTION, {}) if isinstance(data, dict) else None
    if not isinstance(section, dict) or not isinstance(section.get(CAMERAS, {}), dict):
        raise RateError(f"{path} isn't XRService's settings as Frametop knows them "
                        f"({SECTION}.{CAMERAS} isn't a JSON object)")
    return data


def cameras_of(data):
    """The camera mode in XRService's settings: the KEYS that are set ({}: SteamVR's own)."""
    cameras = data.get(SECTION, {}).get(CAMERAS, {})
    return {k: cameras[k] for k in KEYS if k in cameras}


def read_cameras(path=XR_PATH):
    """cameras_of the file (hands/tools/slam-rate.py shows it)."""
    return cameras_of(read_settings(path))


def with_cameras(data, mode):
    """data with the camera mode MODE (HIGH, or {} for SteamVR's own): only KEYS change,
    and a section this leaves empty is taken out, so off leaves the file as SteamVR wrote it."""
    section = data.setdefault(SECTION, {})
    cameras = section.setdefault(CAMERAS, {})
    for key in KEYS:
        cameras.pop(key, None)
    cameras.update(mode)
    if not cameras:
        del section[CAMERAS]
    if not section:
        del data[SECTION]
    return data


def write_cameras(mode, path=XR_PATH):
    """Set the camera mode in XRService's settings, the rest kept. A file that doesn't read is
    left as it is (RateError), and so is one that already has the mode."""
    data = read_settings(path)
    if cameras_of(data) == mode:
        return
    try:
        ft_store.write_json(path, with_cameras(data, mode), indent=4)
    except OSError as e:
        raise RateError(f"{path} couldn't be written ({e})") from None


def state(conf=None, xr_path=XR_PATH, conf_path=CONF_PATH):
    """{"on", "note"}: on while the cameras are in the 60 Hz mode (HIGH, or LEGACY, which the note
    names); note says what doesn't match it, or why the camera settings can't be read. Reads only."""
    conf = ft_conf.read(conf_path) if conf is None else conf
    try:
        cameras = read_cameras(xr_path)
    except RateError as e:
        return {"on": False, "note": f"SteamVR's camera settings can't be used: {e}."}
    on = cameras in (HIGH, LEGACY)
    tracker = all(conf.get(k, CONF_OFF[k]) == v for k, v in CONF_ON.items())
    note = ""
    if cameras == LEGACY:
        note = ("The cameras are in the older 60 Hz mode without controller frames, so the controllers "
                "don't track: turn it off, then on again, to keep them.")
    elif cameras and not on:
        note = (f"The cameras are in another mode ({json.dumps(cameras)}), set outside this switch: "
                "turning it on replaces that mode.")
    elif on and not tracker:
        note = ("The cameras are in the 60 Hz mode but ft-hands isn't set to track every frame "
                "(HANDS_MAX_HZ, HANDS_FULL_RATE): turn it off, then on again.")
    elif tracker and not on:
        note = ("ft-hands is set to track every frame but the cameras aren't in the 60 Hz mode: "
                "turn it on to finish, or on and then off to put ft-hands' own rate back.")
    return {"on": on, "note": note}


def camera_rates(status):
    """What ft-camd's status lines (its journal's text, a line a minute) say of the tracking
    cameras: {"best": the most bright frames a second a camera gave in a minute, "minutes": how
    many full minutes the cameras ran, "dark": the share of their frames that were dark, None
    under 600 frames}. Each line is measured against the one before it (its dark count is a
    running total, and the first line's minute may have begun before the cameras did); a line
    whose clock went back is ft-camd started again, and is the next first line. A minute is full
    when the cameras ran (20 a second or more: with the headset off they give 0 to 5) in it and
    in the minutes before and after it: the headset goes on and comes off part way through one,
    which reads as a lower rate than the cameras' own."""
    best, ran, bright, dark, before = 0.0, [], 0.0, 0, None
    for line in status.splitlines():
        clock = re.match(r"\[(\d+) s\]", line)
        cams = re.findall(r"([0-9]+\.[0-9]) fps \(dark (\d+) ", line)
        if not clock or not cams:
            continue
        now = (int(clock.group(1)), [float(rate) for rate, _ in cams], sum(int(n) for _, n in cams))
        measured = bool(before) and now[0] > before[0] and now[2] >= before[2]
        if measured:
            best = max(best, *now[1])
            bright += sum(now[1]) * (now[0] - before[0])
            dark += now[2] - before[2]
        ran.append(measured and max(now[1]) >= 20)
        before = now
    minutes = sum(a and b and c for a, b, c in zip(ran, ran[1:], ran[2:]))
    return {"best": best, "minutes": minutes, "dark": dark / (bright + dark) if bright + dark >= 600 else None}


def ring_is_live(header, now_ns):
    """Whether cam-ring's first 48 bytes (hands/camd/fhring.h) show a live ft-camd writer:
    magic FHRING01, version 1, positive writer_pid, and heartbeat_ns within RING_STALE_NS."""
    if len(header) < 48:
        return False
    magic, version, writer_pid, heartbeat_ns = struct.unpack_from("<8sI20xqQ", header, 0)
    return (magic == RING_MAGIC and version == RING_VERSION and writer_pid > 0 and heartbeat_ns > 0
            and 0 <= now_ns - heartbeat_ns < RING_STALE_NS)


class Host:
    """The processes this restarts. Tests replace it, or its `user` (handsmode.Host)."""

    def __init__(self, user=None):
        self.user = user or handsmode.Host()

    def restart_hands(self):
        """ft-hands again, if it runs: it reads its settings as it starts. "" or what went wrong
        (exit 5 is systemctl's for a unit that isn't installed: nothing to restart)."""
        r = self.user.systemctl("try-restart", "--no-block", HANDS_UNIT)
        return "" if r.returncode in (0, 5) else (r.stderr.strip() or f"systemctl exit {r.returncode}")

    def running_tracking(self):
        """Which of TRACKING_UNITS are active, activating or reloading, in order: (units, err)."""
        r = self.user.systemctl("show", "-p", "Id,ActiveState", *TRACKING_UNITS)
        if r.returncode != 0:
            return (), r.stderr.strip() or f"systemctl exit {r.returncode}"
        states = {}
        for block in r.stdout.strip().split("\n\n"):
            props = dict(line.split("=", 1) for line in block.splitlines() if "=" in line)
            if props.get("Id"):
                states[props["Id"]] = props.get("ActiveState", "")
        running = tuple(u for u in TRACKING_UNITS if states.get(u) in ("active", "activating", "reloading"))
        return running, ""

    def stop_tracking(self, units):
        """Stop running tracking units cleanly (ft-hands before ft-camd). "" or what went wrong."""
        if not units:
            return ""
        r = self.user.systemctl("stop", *reversed(units))
        return "" if r.returncode in (0, 5) else (r.stderr.strip() or f"systemctl exit {r.returncode}")

    def start_tracking(self, units):
        """Start tracking units in order (ft-camd before ft-hands). "" or what went wrong."""
        if not units:
            return ""
        r = self.user.systemctl("start", "--no-block", *units)
        return "" if r.returncode in (0, 5) else (r.stderr.strip() or f"systemctl exit {r.returncode}")

    def steamvr(self):
        """Whether steamvr.service runs (the tracking units have no Requisite on it: started
        without it, ft-camd would start again every few seconds until SteamVR came back)."""
        r = self.user.systemctl("is-active", handsmode.STEAMVR)
        return r.stdout.strip() in ("active", "activating", "reloading")

    def desktop(self):
        """Whether the Frametop desktop is up (ft-screens runs), as handsmode looks."""
        return self.user.run(["pgrep", "-x", "ft-screens"]).returncode == 0

    def enforce_pause(self):
        """Tell the input relay hand tracking started, as frametop-session.sh does once a desktop
        starts it: while Frametop is paused for a VR game the relay stops it again and starts it
        with the resume (input/game_pause.py enforce; parked or HANDS_MODE=always, it leaves it).
        ft-pause gives a relay 2 s to answer; one that doesn't, or isn't there, changes nothing."""
        self.user.run(["python3", FT_PAUSE, "enforce"], timeout=5)

    def ring_alive(self, ring_path=None):
        """Whether ft-camd's shared-memory ring has a fresh heartbeat (hands/camd/fhring.md)."""
        if ring_path is None:
            runtime = getattr(self.user, "env", {}).get("XDG_RUNTIME_DIR") or f"/run/user/{os.getuid()}"
            ring_path = os.path.join(runtime, "frametop-hands", "cam-ring")
        try:
            with open(ring_path, "rb") as f:
                header = f.read(48)
        except OSError:
            return False
        return ring_is_live(header, time.clock_gettime_ns(time.CLOCK_MONOTONIC))

    def xrservice(self):
        """XRService's process ids (an old one may still be going while a new one starts)."""
        return {int(pid) for pid in self.user.run(["pgrep", "-f", XRSERVICE]).stdout.split()}

    def stop(self, pids):
        """Ask them to stop, each on its own: one that has gone by itself meanwhile (an old one,
        as a new one starts) is no failure. kill says that in the user's language, so it is run
        without one. "" or what went wrong."""
        problems = []
        for pid in sorted(pids):
            r = self.user.run(["env", "LC_ALL=C", "kill", str(pid)])
            if r.returncode != 0 and "No such process" not in r.stderr:
                problems.append(r.stderr.strip() or f"kill {pid}: exit {r.returncode}")
        return "; ".join(problems)

    def wait(self, seconds):
        time.sleep(seconds)


def restart_tracking(host, wait=RESTART_WAIT, step=0.2, old=None):
    """Stop XRService so SteamVR starts a new one, which reads the camera mode: it does after 15 s
    without tracking (its own timer; 16.5 s from the stop, worn 2026-11-23). (restarted, text):
    restarted is None when it wasn't running, False when SteamVR hasn't started a new one yet.
    RateError when XRService couldn't be stopped."""
    old = host.xrservice() if old is None else old
    if not old:
        return None, "The cameras change when SteamVR next starts."
    problem = host.stop(old)
    if problem:
        raise RateError(f"XRService couldn't be stopped ({problem}), so the cameras keep their old "
                        "mode until SteamVR next starts")
    for _ in range(int(wait / step)):
        host.wait(step)
        if host.xrservice() - old:
            return True, "Head tracking restarted with the new camera mode."
    return False, ("SteamVR hasn't restarted head tracking yet: it does when the headset is next worn. "
                   "If the view stays frozen while you wear it, restart SteamVR.")


def wait_for_ring(host, wait=CAMD_WAIT, step=0.2):
    """Wait for ft-camd to publish a live cam-ring before starting ft-hands."""
    if host.ring_alive():
        return True
    for _ in range(int(wait / step)):
        host.wait(step)
        if host.ring_alive():
            return True
    return False


def tracking_wanted(host, conf_path=CONF_PATH):
    """What hand tracking's running hangs on, to compare across --now's restart: whether SteamVR
    runs, HANDS_MODE, and whether the desktop is up."""
    return {"steamvr": host.steamvr(), "mode": handsmode.mode_of(ft_conf.read(conf_path)),
            "desktop": host.desktop()}


def stays_stopped(was, now):
    """Why hand tracking that ran before --now stopped it isn't started again: "" to start it.
    WAS and NOW are tracking_wanted's, from before the stop and from just before the start. What
    ended meanwhile would have stopped it had it still run, so starting it would undo that."""
    if was["steamvr"] and not now["steamvr"]:
        return "SteamVR stopped meanwhile, so it starts with SteamVR"
    if now["mode"] == "off" and was["mode"] != "off":
        return "it was turned off meanwhile"
    if now["mode"] == "frametop" and was["desktop"] and not now["desktop"]:
        return "the Frametop desktop closed meanwhile, so it starts with the desktop"
    return ""


def start_again(host, units, was, conf_path=CONF_PATH, ring=False):
    """Start the tracking UNITS --now stopped, unless they should no longer run (stays_stopped).
    With RING, ft-camd first and ft-hands once its ring is live. Then the input relay hears of it
    (Host.enforce_pause). (why they stay stopped, what went wrong): both "" when they started."""
    why = stays_stopped(was, tracking_wanted(host, conf_path))
    if why:
        return why, ""
    if ring:
        problem = host.start_tracking((CAMD_UNIT,))
        if not problem:
            wait_for_ring(host)
            problem = host.start_tracking((HANDS_UNIT,))
    else:
        problem = host.start_tracking(units)
    if not problem:
        host.enforce_pause()
    return "", problem


def record_choice(path):
    """Note at PATH that the mode was chosen, so `default` leaves it as it is. False if that
    couldn't be written (the next install turns it on again)."""
    try:
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8") as f:
            f.write("chosen\n")
        return True
    except OSError:
        return False


def switch(on, host=None, conf_path=CONF_PATH, xr_path=XR_PATH, chosen_path=None):
    """Write the three settings for ON or off; a setting that already reads so is left as it is.
    The cameras go first (a file that doesn't read stops it there, with nothing changed). If
    frametop.conf then can't be written, what was written is put back, so the two don't part,
    and the error says so, or says what stayed changed. With a host, apply them now. The text
    to show; RateError when something wasn't written or applied. CHOSEN_PATH: record_choice there
    once the settings are written (main passes it; tests name their own)."""
    before = read_cameras(xr_path)
    write_cameras(HIGH if on else {}, xr_path)
    conf, written = ft_conf.read(conf_path), {}
    try:
        for key, value in (CONF_ON if on else CONF_OFF).items():
            was = conf.get(key, CONF_OFF[key])
            if was != value:  # off with nothing set writes nothing (uninstall.sh)
                ft_conf.set_value(key, value, conf_path)
                written[key] = was
    except OSError as e:
        try:
            write_cameras(before, xr_path)
            for key, was in written.items():
                ft_conf.set_value(key, was, conf_path)
            kept = "the cameras' mode and ft-hands' settings are as they were"
        except (RateError, OSError) as again:
            now = "on" if state(None, xr_path, conf_path)["on"] else "off"
            kept = (f"and what was written couldn't be put back ({again}): the switch reads {now} now, "
                    "so set it again once the files can be written")
        raise RateError(f"{conf_path} couldn't be written ({e}); {kept}") from None
    if chosen_path:
        record_choice(chosen_path)
    said = f"{NAME} {'on' if on else 'off'}."
    if host is None:
        return said + " It counts from SteamVR's next start."
    running, problem = host.running_tracking()
    if problem:
        raise RateError(f"The settings are written, but hand tracking couldn't be queried ({problem}): "
                        "restart SteamVR to apply them")
    old = host.xrservice()
    if not old:
        if HANDS_UNIT in running:
            problem = host.restart_hands()
            if problem:
                raise RateError(f"The settings are written, but ft-hands couldn't be restarted ({problem}): "
                                "restart SteamVR to apply them")
        return said + " The cameras change when SteamVR next starts."
    was = tracking_wanted(host, conf_path) if running else None
    if running:
        problem = host.stop_tracking(running)
        if problem:
            raise RateError(f"The settings are written, but hand tracking couldn't be stopped ({problem}): "
                            "restart SteamVR to apply them")
    # Stopped here, and started again on every way out: an error or a signal on the way (the
    # program's own handlers leave through here) mustn't leave hand tracking off.
    pending = running
    try:
        try:
            restarted, tracking_said = restart_tracking(host, old=old)
        except RateError as e:
            raise RateError(f"The settings are written, but {e}") from None
        if not running:
            return said + " " + tracking_said
        both = CAMD_UNIT in running and HANDS_UNIT in running
        why, problem = start_again(host, running, was, conf_path, ring=bool(restarted) and both)
        pending = ()
        if problem:
            raise RateError(f"The settings are written, but hand tracking couldn't be started ({problem}): "
                            "restart SteamVR to apply them")
        return said + " " + tracking_said + (f" Hand tracking stays stopped: {why}." if why else "")
    finally:
        if pending:
            start_again(host, pending, was, conf_path)


def default(conf_path=CONF_PATH, xr_path=XR_PATH, chosen_path=CHOSEN_PATH):
    """The install's step: the mode on, without --now (it counts from SteamVR's next start),
    unless it was chosen before (CHOSEN_PATH) or the cameras are in a mode set outside the
    switch. The older mode (LEGACY) is put in the new one. The text to show; RateError as switch."""
    if os.path.exists(chosen_path):
        on = state(None, xr_path, conf_path)["on"]
        return f"{NAME}: {'on' if on else 'off'}, as chosen before (Frametop Settings' Hands page)."
    cameras = read_cameras(xr_path)
    if cameras not in ({}, HIGH, LEGACY):
        return (f"{NAME}: left off, as the cameras are in another mode ({json.dumps(cameras)}), set "
                "outside Frametop Settings: turn it on there to replace that mode.")
    said = switch(True, None, conf_path, xr_path, chosen_path)
    return said.replace(".", " (the default).", 1)


def main(argv, conf_path=CONF_PATH, xr_path=XR_PATH, chosen_path=CHOSEN_PATH):
    cmd = argv[0] if argv else "status"
    if cmd == "status" and argv[1:] in ([], ["--json"]):
        st = state(None, xr_path, conf_path)
        if "--json" in argv:
            print(json.dumps(st))
        else:
            print(f"{NAME}: " + ("on" if st["on"] else "off"))
            if st["note"]:
                print(st["note"])
        return 0
    if cmd in ("on", "off") and argv[1:] in ([], ["--now"]):
        try:
            print(switch(cmd == "on", Host() if "--now" in argv else None, conf_path, xr_path, chosen_path))
        except RateError as e:
            print(f"handsrate: {e}", file=sys.stderr)
            return 1
        return 0
    if cmd == "default" and not argv[1:]:
        try:
            print(default(conf_path, xr_path, chosen_path))
        except RateError as e:
            print(f"handsrate: {e}", file=sys.stderr)
            return 1
        return 0
    print("usage: handsrate.py status [--json] | on [--now] | off [--now] | default", file=sys.stderr)
    return 2


if __name__ == "__main__":
    # A signal while --now waits (Frametop Settings closing, a terminal hanging up) leaves through
    # switch's finally, which starts hand tracking again. Nothing can be done about a SIGKILL.
    for _sig in (signal.SIGTERM, signal.SIGHUP):
        signal.signal(_sig, lambda n, _frame: sys.exit(128 + n))
    sys.exit(main(sys.argv[1:]))
