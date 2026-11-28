"""The camera recorder's transient systemd user units: a recording (frametop-camrec.service) and
one per recording being saved (frametop-camsave-STAMP.service).

Units, not child processes: a Frametop command's own unit ends with the command, and what it
started with it, while a recording has to outlast the button press that started it.
"""
import os
import subprocess

RECORD_UNIT = "frametop-camrec.service"
SAVE_PREFIX = "frametop-camsave-"


def env():
    """The user manager's bus: inside the Frametop desktop XDG_RUNTIME_DIR and the session bus
    are the desktop's own, where systemctl --user doesn't reach it."""
    runtime = f"/run/user/{os.getuid()}"
    return dict(os.environ, XDG_RUNTIME_DIR=runtime, DBUS_SESSION_BUS_ADDRESS=f"unix:path={runtime}/bus")


def run(cmd, timeout=20):
    try:
        return subprocess.run(cmd, env=env(), stdin=subprocess.DEVNULL, capture_output=True, text=True,
                              timeout=timeout)
    except (OSError, subprocess.TimeoutExpired) as e:
        return subprocess.CompletedProcess(cmd, 1, "", str(e))


def start(unit, description, command, properties=()):
    """Start COMMAND as UNIT. "" or what went wrong (a unit by that name already runs, mostly)."""
    r = run(["systemd-run", "--user", "--collect", "--quiet", "--no-block", f"--unit={unit}",
             f"--description={description}", *(f"--property={p}" for p in properties), "--", *command])
    return "" if r.returncode == 0 else (r.stderr.strip().splitlines() or [f"systemd-run exit {r.returncode}"])[-1]


def active(unit):
    return run(["systemctl", "--user", "is-active", unit]).stdout.strip() in ("active", "activating", "deactivating")


def interrupt(unit):
    """SIGINT to the unit's main process only: it ends its helpers itself, in order."""
    r = run(["systemctl", "--user", "kill", "--kill-whom=main", "--signal=SIGINT", unit])
    return "" if r.returncode == 0 else (r.stderr.strip() or f"systemctl exit {r.returncode}")


def saving():
    """The save units still going."""
    out = run(["systemctl", "--user", "list-units", "--no-legend", "--plain", "--state=active,activating",
               SAVE_PREFIX + "*"]).stdout
    return [line.split()[0] for line in out.splitlines() if line.split()]
