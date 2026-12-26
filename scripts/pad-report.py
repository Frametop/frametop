#!/usr/bin/env python3
"""Record where a gamepad's presses go missing, for a report on missed button presses in games.

Run it on the Frame in a terminal with the game already open, once for each way of playing:
  scripts/pad-report.py panel [SECONDS]      the game on a Frametop panel
  scripts/pad-report.py theater [SECONDS]    the same game in SteamVR's theater
It waits for the pad's first press, records for SECONDS (120), and writes
~/frametop-pad-report-<panel|theater>-<time>.txt with:
  - each press at a DualSense, a Steam Controller or another gamepad that never came to Steam's virtual
    pad, which is what the game reads
  - how long the others took, and the shortest press the game could see
  - when the game did no GPU work for 50 ms or more, and the presses that came and went in there
  - the input relay's log for the same time
It only reads: no pad is taken from Steam, and nothing is pressed. Only the pads' buttons are recorded.
Bluetooth addresses are masked.
"""
import fcntl
import glob
import os
import re
import select
import signal
import struct
import subprocess
import sys
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [HERE, os.path.join(HERE, "..", "input")]
import ft_evdev  # noqa: E402
import padreport  # noqa: E402
import steamctl_report  # noqa: E402

STEAM_PAD = (0x28DE, 0x11FF)
DUALSENSE = {(0x054C, 0x0CE6), (0x054C, 0x0DF2)}  # and the Edge
STEAM_CONTROLLER = (steamctl_report.VENDOR, steamctl_report.PRODUCT_BLUETOOTH)
BTN_SOUTH = 0x130
STEAMVR = "250820"  # its own programs carry its app id
SAMPLE = 0.004  # s between looks at the game's GPU time
RESCAN = 1.0  # s: Steam makes its virtual pads as games start
WAIT = 300  # s for the first press


def read(path):
    try:
        with open(path, errors="replace") as f:
            return f.read()
    except OSError:
        return ""


class Hidraw:
    """A pad read beside Steam from its hidraw node: every reader gets each report."""

    def __init__(self, path, ids):
        self.name, self.steam, self.kind = ids[2], False, ids[:2]
        self.fd = os.open(path, os.O_RDONLY | os.O_NONBLOCK)
        self.before = frozenset()
        self.reports = 0

    def states(self):
        data = os.read(self.fd, 256)
        self.reports += 1
        if self.kind in DUALSENSE:
            down = padreport.dualsense(data)
            return [] if down is None else [down]
        state = steamctl_report.parse(data[1:]) if data[:1] == b"\x45" else None
        if state is None:
            return []
        self.before = state.pressed(self.before)
        return [padreport.steam_controller(self.before)]


class EvdevPad:
    """Steam's virtual pad, or one only the kernel's driver knows."""

    def __init__(self, path, ids):
        self.name, self.steam = ids[2], ids[:2] == STEAM_PAD
        self.fd = os.open(path, os.O_RDONLY | os.O_NONBLOCK)
        self.reports = 0
        most = {}
        axes = bytearray(8)
        fcntl.ioctl(self.fd, ft_evdev.eviocgbit(ft_evdev.EV_ABS, len(axes)), axes)
        for code in (*padreport.TRIGGERS, *padreport.HID_TRIGGERS):
            if not axes[code // 8] >> code % 8 & 1:
                continue
            info = bytearray(24)  # struct input_absinfo: value, minimum, maximum, ...
            try:
                fcntl.ioctl(self.fd, ft_evdev.ior("E", 0x40 + code, 24), info)
                most[code] = struct.unpack_from("i", info, 8)[0]
            except OSError:
                pass
        self.pad = padreport.Evdev(most)

    def states(self):
        out = []
        data = os.read(self.fd, ft_evdev.EVENT.size * 64)
        for *_, etype, code, value in ft_evdev.EVENT.iter_unpack(data):
            down = self.pad.feed(etype, code, value)
            if etype == ft_evdev.EV_SYN:
                out.append(down)
                self.reports += 1
        return out


def hidraws():
    """{node: (vendor, product, name)} of the pads read from hidraw."""
    found = {}
    for uevent in glob.glob("/sys/class/hidraw/*/device/uevent"):
        fields = dict(ln.split("=", 1) for ln in read(uevent).splitlines() if "=" in ln)
        try:
            _bus, vendor, product = (int(v, 16) for v in fields.get("HID_ID", "").split(":"))
        except ValueError:
            continue
        if (vendor, product) in DUALSENSE or (vendor, product) == STEAM_CONTROLLER:
            found["/dev/" + uevent.split("/")[-3]] = (vendor, product, fields.get("HID_NAME", "gamepad"))
    return found


def evdevs():
    """{node: (vendor, product, name)} of the gamepads on evdev."""
    found = {}
    for block in read("/proc/bus/input/devices").split("\n\n"):
        ids = re.search(r"Vendor=(\w+) Product=(\w+)", block)
        name, event = re.search(r'N: Name="(.*)"', block), re.search(r"H: Handlers=.*\b(event\d+)", block)
        keys = re.search(r"B: KEY=([0-9a-f ]+)", block)
        if not (ids and name and event and keys):
            continue
        bits = int("".join(w.rjust(16, "0") for w in keys.group(1).split()), 16)
        if bits >> BTN_SOUTH & 1:
            found["/dev/input/" + event.group(1)] = (int(ids.group(1), 16), int(ids.group(2), 16), name.group(1))
    return found


class Pads:
    """The open pads, looked for again each RESCAN."""

    def __init__(self, log):
        self.open, self.log = {}, log

    def scan(self):
        raw, ev = hidraws(), evdevs()
        raw_ids = {ids[:2] for ids in raw.values()}
        # (one read from hidraw has an evdev node too: once is enough)
        want = {**{p: (Hidraw, i) for p, i in raw.items()},
                **{p: (EvdevPad, i) for p, i in ev.items() if i[:2] not in raw_ids}}
        for path in self.open.keys() - want.keys():
            self.close(path)
        for path in want.keys() - self.open.keys():
            make, ids = want[path]
            try:
                self.open[path] = make(path, ids)
                self.log(f"reading {ids[2]!r} ({ids[0]:04x}:{ids[1]:04x}, {path})")
            except OSError as e:
                self.log(f"can't read {ids[2]!r} ({path}): {e}")

    def close(self, path):
        pad = self.open.pop(path)
        os.close(pad.fd)
        self.log(f"{pad.name!r} went away ({path})")
        return pad

    def poll(self, timeout):
        """[(pad, state)] as they come."""
        by_fd = {pad.fd: (path, pad) for path, pad in self.open.items()}
        out = []
        for fd in select.select(list(by_fd), [], [], timeout)[0]:
            path, pad = by_fd[fd]
            try:
                out += [(pad, state) for state in pad.states()]
            except BlockingIOError:
                pass
            except OSError:
                out.append((pad, frozenset()))
                self.close(path)
        return out


class GpuWatch(threading.Thread):
    """When a Steam game's GPU time goes up, from its /proc fdinfo: a sample each SAMPLE."""

    def __init__(self, log):
        super().__init__(daemon=True)
        self.log, self.work, self.stopped = log, [], threading.Event()
        self.samples = 0

    @staticmethod
    def engine(path):
        found = re.search(r"^drm-engine-gpu:\s*(\d+)", read(path), re.M)
        return int(found.group(1)) if found else None

    def times(self):
        """{fdinfo path: GPU ns} of each process Steam started for a game."""
        out = {}
        for proc in glob.glob("/proc/[0-9]*"):
            app = re.search(r"(?:^|\0)SteamAppId=([1-9]\d*)", read(proc + "/environ"))
            if not app or app.group(1) == STEAMVR:
                continue
            clients = set()
            for path in glob.glob(proc + "/fdinfo/*"):
                text = read(path)
                client = re.search(r"^drm-client-id:\s*(\d+)", text, re.M)
                if client and client.group(1) not in clients:
                    clients.add(client.group(1))
                    out[path] = self.engine(path) or 0
        return out

    def find(self):
        """The fdinfo of the game's busiest GPU client, or None."""
        before = self.times()
        if self.stopped.wait(0.5):
            return None
        grown = {path: ns - before.get(path, ns) for path, ns in self.times().items()}
        best = max(grown, key=grown.get, default=None)
        return best if best and grown[best] > 0 else None

    def run(self):
        while not self.stopped.is_set():
            path = self.find()
            if path is None:
                self.stopped.wait(1)
                continue
            self.log(f"the game: {read('/proc/' + path.split('/')[2] + '/comm').strip()}")
            last, quiet = None, time.monotonic()
            while not self.stopped.wait(SAMPLE):
                ns, now = self.engine(path), time.monotonic()
                if ns is None or now - quiet > 5:
                    self.log("the game's GPU work ended")
                    break
                self.samples += 1
                if ns != last:
                    if last is not None:
                        self.work.append(now)
                    last, quiet = ns, now


def main():
    if len(sys.argv) not in (2, 3) or sys.argv[1] not in ("panel", "theater"):
        sys.exit(__doc__)
    part, seconds = sys.argv[1], float(sys.argv[2]) if len(sys.argv) > 2 else 120
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(1))
    begun, notes = time.monotonic(), []

    def log(text):
        notes.append(f"{time.monotonic() - start[0]:7.2f}  {text}")
        print(text, flush=True)

    start = [begun]
    pads, game = Pads(log), GpuWatch(log)
    pads.scan()
    game.start()
    if not any(not p.steam for p in pads.open.values()):
        print("No gamepad yet: turn it on.")
    print(f"Go to the game and play. The recording ({part}) starts at the pad's first press and takes "
          f"{seconds:g} seconds.", flush=True)
    presses, recording, scanned = {}, None, time.monotonic()
    while True:
        now = time.monotonic()
        if recording is None and now - begun > WAIT or recording is not None and now >= recording + seconds:
            break
        if now - scanned >= RESCAN:
            scanned = now
            pads.scan()
        if not pads.open:
            time.sleep(0.2)
            continue
        for pad, down in pads.poll(0.2):
            at = time.monotonic()
            if recording is None:
                if not down or pad.steam:
                    continue
                recording = at
                print("Recording.", flush=True)
            presses.setdefault((pad.name, pad.steam), padreport.Presses()).feed(down, at)
    end = time.monotonic()
    game.stopped.set()
    game.join(2)
    if recording is None:
        sys.exit(f"No press came in {WAIT} seconds: nothing recorded.")

    done = {key: p.end(end) for key, p in presses.items()}
    real = sorted((p for (_, steam), ps in done.items() if not steam for p in ps), key=lambda p: p.at)
    virtual = sorted((p for (_, steam), ps in done.items() if steam for p in ps), key=lambda p: p.at)
    lines = [f"Frametop pad report: {part}, {time.strftime('%Y-%m-%d %H:%M:%S')}", "",
             *padreport.summary(real, virtual, [t for t in game.work if t >= recording], recording, end),
             f"(the game's GPU time was looked at {game.samples / max(1e-9, end - begun):.0f} times a second)", "",
             f"===== What was read (seconds from the script's start; the recording began at {recording - begun:.2f})", *notes, "",
             "===== The input relay's log"]
    since = time.strftime("%Y-%m-%d %H:%M:%S", time.localtime(time.time() - (end - recording) - 5))
    lines.append(subprocess.run(["journalctl", "--user", "-u", "frametop-input-relay", "--since", since, "--no-pager",
                                 "-o", "short-precise"], capture_output=True, text=True, check=False).stdout)
    text = re.sub(r"([0-9a-fA-F]{2}:){5}[0-9a-fA-F]{2}", "xx:xx:xx:xx:xx:xx", "\n".join(lines) + "\n")
    path = os.path.expanduser(f"~/frametop-pad-report-{part}-{time.strftime('%Y%m%d-%H%M%S')}.txt")
    with open(path, "w") as f:
        f.write(text)
    print("\n".join(lines[2:12]))
    print(f"Written to {path}")


if __name__ == "__main__":
    main()
