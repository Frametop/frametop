"""The install itself: get.sh --release, run on the host in a transient user service, and what
the window reads back from it. Uninstalling runs the same way (uninstall.sh --yes), in the same
service, with state.json's "kind" saying which it was, and so does taking the Quest 3 hand model
off a Quest (the installed release's hands/quest/extract.sh, kind "quest": quest.py).

The service (UNIT) is what makes the install outlive the window: closing the window, or the
window dying with a SteamVR restart, leaves it running, and opening the installer again finds it.
A reboot or a crash ends it; state.json still says what was picked, and with no result next to
it, the window offers to run the same install again. get.sh resumes a download cut short, and
install.sh finishes an install cut short, so running it again picks up where it stopped.

  ~/.cache/frametop-installer/state.json   what was picked, written when an install or uninstall starts
  ~/.cache/frametop-installer/install.log  the install's output (the service's stdout)
  ~/.cache/frametop-installer/result       its exit status, written by run-install.sh at the end
"""
import json
import re
import time
from dataclasses import dataclass, field

from . import host

UNIT = "frametop-installer"
FRAMEDROP_UNIT = "frametop-framedrop-install"   # FrameDrop's window's install (framedrop/installer)
STATE = host.CACHE / "state.json"
LOG = host.CACHE / "install.log"
RESULT = host.CACHE / "result"
SOCKET = f"/run/user/{host.UID}/frametop-installer/askpass"


def unit_state(unit=UNIT):
    """The service's ActiveState, or None when systemctl couldn't say (a timeout, a failed
    flatpak-spawn). A unit that doesn't exist reads "inactive", so None never means it's gone."""
    code, out, _ = host.run(["systemctl", "--user", "show", "-P", "ActiveState", unit], timeout=15)
    state = out.decode("utf-8", "replace").strip()
    return state if code == 0 and state else None


def install_args(version, flags, dry_run=False):
    if dry_run:
        return ["/usr/bin/bash", str(host.BIN / "fake-install.sh")]
    return ["/usr/bin/bash", str(host.BIN / "get.sh"), "--release", "--version", version, *flags]


def uninstall_args(flags, dry_run=False):
    """uninstall.sh asking nothing, leaving the installer's cache (this script and its log) alone."""
    return ["/usr/bin/bash", str(host.BIN / "uninstall.sh"), "--yes", "--from-installer",
            *(["--dry-run"] if dry_run else []), *flags]


def quest_args(dry_run=False, export="", bundled=False):
    """The installed release's hands/quest/extract.sh (it needs that release's image: its adb and Python), reading
    the firmware export EXPORT (a host path) instead of a Quest when it's given. BUNDLED: the installer's own copy
    (host.BIN/quest/extract.sh, host.stage_quest's), on the installed release, for a release without full ZIP support."""
    # ($$: systemd-run's command line expands $NAME and ${NAME}, and a path may hold a $)
    source = ["--export", export.replace("$", "$$")] if export else []
    if dry_run:
        return ["/usr/bin/bash", str(host.BIN / "fake-quest.sh"), *source]
    if export and bundled:
        return ["/usr/bin/env", f"FRAMETOP_RELEASE={host.CURRENT}", "/usr/bin/bash", str(host.BIN / "quest" / "extract.sh"),
                *source]
    return ["/usr/bin/bash", str(host.QUEST_EXTRACT), *source]


def start_quest(askpass, dry_run=False, export="", bundled=False):
    """Start extract.sh in the same service: it needs sudo (askpass) for its udev rule, and for ft-npud."""
    if export and bundled and not dry_run:
        try:
            host.stage()
            host.stage_quest()
        except OSError as e:
            return f"couldn't put the Quest 3 export reader in {host.BIN / 'quest'}: {e}"
    return _launch({"kind": "quest", "version": "", "flags": [], "restart": False, "export": bool(export)},
                   quest_args(dry_run, export, bundled), False, askpass, dry_run,
                   "Quest 3 hand model (Frametop Installer)")


def start(version, channel, flags, restart, askpass, dry_run=False):
    """Start the install's service. Returns "" or why it didn't start. ("" too when systemd-run
    took too long to say: the install may be running, and the progress page finds out.)"""
    return _launch({"kind": "install", "version": version, "channel": channel, "flags": list(flags),
                    "restart": bool(restart)}, install_args(version, flags, dry_run),
                   restart and not dry_run, askpass, dry_run, "Frametop install (Frametop Installer)")


def start_uninstall(flags, askpass, dry_run=False):
    """Start uninstall.sh in the same service, with the --delete and --keep FLAGS picked. It ends
    with 3 when the headset has to restart before the rest can go (uninstall.py's outcome)."""
    return _launch({"kind": "uninstall", "version": "", "flags": list(flags), "restart": False},
                   uninstall_args(flags, dry_run), False, askpass, dry_run,
                   "Frametop uninstall (Frametop Installer)")


def _launch(picked, argv, restart, askpass, dry_run, description):
    if unit_state(FRAMEDROP_UNIT) == "activating":
        return ("FrameDrop is installing Frametop. Let it finish, then open Frametop Installer "
                "again.")
    host.stage()
    was = [(f, f.read_bytes() if f.is_file() else None) for f in (STATE, RESULT, LOG)]
    host.run(["systemctl", "--user", "stop", f"{UNIT}.service"], timeout=30)
    host.run(["systemctl", "--user", "reset-failed", f"{UNIT}.service"], timeout=10)
    RESULT.unlink(missing_ok=True)
    LOG.write_bytes(b"")
    save_state(dict(picked, sudo=bool(askpass), dry_run=bool(dry_run), started=int(time.time()), seen=False))
    cmd = ["systemd-run", "--user", f"--unit={UNIT}", f"--description={description}",
           "--property=Type=oneshot", "--property=RemainAfterExit=yes",
           f"--property=StandardOutput=truncate:{LOG}", "--property=StandardError=inherit",
           f"--setenv=HOME={host.HOME}", "--setenv=PATH=/usr/local/bin:/usr/bin:/bin", "--setenv=TERM=dumb",
           f"--working-directory={host.HOME}", "--quiet", "--no-block"]
    if askpass:
        cmd += [f"--setenv=SUDO_ASKPASS={host.BIN / 'askpass'}", f"--setenv=FRAMETOP_ASKPASS_SOCKET={SOCKET}"]
    cmd += ["/usr/bin/bash", str(host.BIN / "run-install.sh"), str(host.CACHE), "1" if restart else "0", "--", *argv]
    code, _, err = host.run(cmd, timeout=30)
    if code in (0, 124):   # (124, host.run's timeout: it may have started, so its state stays)
        return ""
    for f, old in was:   # nothing started: the next open finds what the last install left (its
        f.unlink(missing_ok=True) if old is None else f.write_bytes(old)   # log too), not a new "unfinished" one
    return err.decode("utf-8", "replace").strip() or f"systemd-run failed ({code})"


def stop():
    """End the install's service: its Stop install button. Everything in it ends as a power-off would
    end it, so Install again picks up where it stopped. Returns "" or why it didn't stop."""
    state = load_state() or {"version": ""}
    save_state(dict(state, stopped=True))
    code, _, err = host.run(["systemctl", "--user", "stop", "--no-block", f"{UNIT}.service"], timeout=15)
    if code == 0:
        return ""
    save_state(state)
    return err.decode("utf-8", "replace").strip() or f"systemctl failed ({code})"


def save_state(state):
    tmp = STATE.with_suffix(".tmp")
    tmp.write_text(json.dumps(state))
    tmp.replace(STATE)


def load_state():
    try:
        s = json.loads(STATE.read_text())
        return s if isinstance(s, dict) and isinstance(s.get("version"), str) else None
    except (OSError, ValueError):
        return None


def result():
    """The install's exit status, or None while it hasn't finished (or never will: a reboot)."""
    try:
        return int(RESULT.read_text().strip())
    except (OSError, ValueError):
        return None


def where_things_are(state, unit, rc, now=None):
    """What the window opens on: "running", "done", "failed", "unfinished" (stopped with no result:
    a restart or crash), or "new". unit None (systemctl couldn't say) counts as running until a
    result says otherwise, so one failed check doesn't end a live install."""
    if unit == "activating" or (unit in (None, "deactivating") and state and rc is None):
        return "running"   # (deactivating: stopping, until what runs in it has ended)
    if not state:
        return "new"
    if rc is None:
        # systemd-run --no-block: the service can show inactive for a moment after it starts
        if unit in ("inactive", "") and (now or time.time()) - state.get("started", 0) < 5:
            return "running"
        return "unfinished"
    if rc == 0:
        return "new" if state.get("seen") else "done"
    return "new" if state.get("seen") else "failed"


# --- reading the log

STEP = re.compile(r"^== (\d+)/(\d+) (.*)$")
UNINSTALL_STEP = re.compile(r"^== Step (\d+) of (\d+): (.*)$")   # uninstall.sh's
# curl's progress meter: % Total % Received % Xferd Dload Upload Total Spent Left Speed
METER = re.compile(r"^\s*(\d{1,3})\s+([\d.]+[kMGT]?)\s+\d{1,3}\s+([\d.]+[kMGT]?)\s+\d")
# its line before the meter when it resumes: the meter counts only what's left from there
RESUMED = re.compile(r"^\*\* Resuming transfer from byte position (\d+)")
# scripts/net.sh's, and the Python downloads' (scripts/framespace-demo.py)
DROPPED = re.compile(r"^(The network|download) dropped")
METER_HEAD = re.compile(r"^\s*(% Total|Dload\s+Upload)")
ANSI = re.compile(r"\x1b\[[0-9;]*[A-Za-z]")
DOWNLOAD_SHARE = 0.35    # of the bar: the 1.2 GB download
LOAD_AT = 0.40           # the image loading into podman (install-release.sh's step 0)


def _bytes(size):
    """curl's 57.23M as bytes."""
    unit = " kMGT".find(size[-1])
    return float(size[:-1]) * 1024 ** unit if unit > 0 else float(size)


def _size(n):
    """Bytes as the progress page says them: 412M, 1.2G."""
    return f"{n / 1024 ** 3:.1f}G" if n >= 1024 ** 3 else f"{n / 1024 ** 2:.0f}M"


def _text(line):
    return ANSI.sub("", line.decode("utf-8", "replace"))


@dataclass
class Progress:
    fraction: float = 0.0
    step: str = "Starting"
    download: str = ""
    lines: list = field(default_factory=list)   # log lines to show, without curl's meter
    waiting: bool = False   # the network dropped, and the install waits for it
    _resumed: int = 0       # where the download resumed, in bytes
    _partial: bytes = b""   # the line a read stopped in: decoded whole, once the rest of it comes

    def feed(self, data):
        """Take more of the log (bytes). Returns the new lines to show."""
        *chunks, self._partial = re.split(rb"[\r\n]", self._partial + data)
        return self._take([_text(c) for c in chunks])

    def flush(self):
        rest, self._partial = self._partial, b""
        return self._take([_text(rest)]) if rest else []

    def _take(self, chunks):
        new = []
        for line in chunks:
            if not line.strip():
                continue
            m = METER.match(line)
            if m:
                if not _bytes(m[2]):   # nothing from the server yet: what's shown stays
                    continue
                self.waiting = False
                pct, got, total = int(m[1]), m[3], m[2]
                if self._resumed:
                    had, rest = self._resumed + _bytes(got), self._resumed + _bytes(total)
                    pct, got, total = int(100 * had / rest), _size(had), _size(rest)
                cols = line.split()
                left = cols[10] if len(cols) >= 12 and ":" in cols[10] else ""
                self.download = f"Downloaded {got}B of {total}B ({pct}%)" + (f", {left} left" if left else "")
                self.fraction = max(self.fraction, DOWNLOAD_SHARE * pct / 100)
                continue
            if METER_HEAD.match(line):
                continue
            if r := RESUMED.match(line):
                self._resumed = int(r[1])
                continue
            new.append(line)
            # Any other line but curl's own error, and its retries', means it goes on.
            self.waiting = bool(DROPPED.match(line)) or (self.waiting and line.startswith("curl: "))
            s = STEP.match(line)
            if s:
                n, total, what = int(s[1]), max(int(s[2]), 1), s[3]
                if n == 0:
                    self.fraction = max(self.fraction, LOAD_AT)
                    self.step = what[:1].upper() + what[1:]
                else:
                    self.fraction = max(self.fraction, LOAD_AT + (1 - LOAD_AT - 0.04) * (n - 1) / total)
                    self.step = f"Step {n} of {total}: {what}"
                self.download = ""
            elif u := UNINSTALL_STEP.match(line):
                n, total = int(u[1]), max(int(u[2]), 1)
                self.fraction = max(self.fraction, (n - 0.5) / total)
                self.step = f"Step {n} of {total}: {u[3][:1].upper() + u[3][1:]}"
            elif line.startswith("== Restart the headset"):
                self.step = "Restart the headset to finish"
            elif line.startswith("Downloading "):
                self.step, self._resumed = "Downloading Frametop (about 1.2 GB)", 0
            elif line.startswith("Checked Frametop.zip"):
                self.fraction = max(self.fraction, DOWNLOAD_SHARE + 0.01)
                self.step, self.download = "Checked the download", ""
            elif line.startswith("Unpacking "):
                self.fraction = max(self.fraction, DOWNLOAD_SHARE + 0.03)
                self.step = "Unpacking the download"
            elif line.startswith("== Done"):
                self.fraction = max(self.fraction, 0.98)
                self.step = "Finishing"
            elif line.startswith("== Restarting SteamVR"):
                self.fraction, self.step = 1.0, "Restarting SteamVR"
        self.lines += new
        return new
