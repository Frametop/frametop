"""Passive Steam PIN observer: diagnostic or opt-in access leases with --watch.

Inactive flags precede Steam's initial PIN screen: a new UI session must first
show and dismiss a mandatory lock. Private boot/UI/suspend-bound evidence permits
warm observer restarts, but never substitutes for a fresh current-state query.
Never fetch the settings object over CDP: it can contain the user's PIN.
Steam alone controls locking and authentication; this module never requests either.
"""
import argparse
import json
import math
import fcntl
import os
import signal
import stat
import sys
import tempfile
import time
from pathlib import Path

import steamui

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "conf"))
import ft_pinlock  # noqa: E402


# Return only explicit booleans and a UI-context generation. Do not return settings,
# active props, account names, callbacks, PIN values, or authentication tickets.
SNAPSHOT = """(() => {
    const s = window.securitystore;
    if (!s || typeof s.GetSettings !== 'function' ||
        typeof s.GetActiveLockScreenProps !== 'function' ||
        typeof s.IsLockScreenActive !== 'function' ||
        typeof s.BResettingPIN !== 'function') return null;
    const settings = s.GetSettings();
    const props = s.GetActiveLockScreenProps();
    if (!settings || props === undefined ||
        typeof settings.bLockOnWake !== 'boolean' ||
        typeof settings.bLockDesktopMode !== 'boolean') return null;
    return {
        generation: performance.timeOrigin,
        active: s.IsLockScreenActive(),
        mandatory: props !== null && props.preventCancel === true,
        resetting: s.BResettingPIN(),
        configured: settings.bLockOnWake || settings.bLockDesktopMode
    };
})()"""

def atomic_text(path, text):
    fd, temporary = tempfile.mkstemp(prefix=".frametop-pin-", dir=path.parent)
    try:
        with os.fdopen(fd, "w") as output:
            output.write(text)
        os.replace(temporary, path)
    finally:
        if os.path.exists(temporary):
            os.unlink(temporary)


def publish(permit, stamp):
    """Atomic, private, boot-local state; request time dates the access lease."""
    atomic_text(ft_pinlock.STATE, f"FTPIN1 {int(permit)} {stamp[0]} {stamp[1]} {os.getpid()}\n")


def proof_path():
    return ft_pinlock.STATE.with_name("frametop-pin-proof")


def boot_id():
    return Path("/proc/sys/kernel/random/boot_id").read_text().strip()


def forget_proof():
    proof_path().unlink(missing_ok=True)


def save_proof(generation, stamp):
    """Historical observation, NOT an access lease; valid only with a fresh query."""
    atomic_text(proof_path(), json.dumps(dict(version=1, generation=generation,
                                             boot_id=boot_id(), boot=stamp[0], mono=stamp[1])) + "\n")


def load_proof(stamp):
    """Restore only same-boot evidence that has not crossed a suspend."""
    try:
        fd = os.open(proof_path(), os.O_RDONLY | os.O_CLOEXEC | os.O_NOFOLLOW | os.O_NONBLOCK)
        try:
            info = os.fstat(fd)
            if (not stat.S_ISREG(info.st_mode) or info.st_uid != os.getuid() or
                    info.st_mode & 0o077 or not 0 < info.st_size < 256):
                return None
            record = json.loads(os.read(fd, 256).decode("ascii"))
        finally:
            os.close(fd)
        if (not isinstance(record, dict) or set(record) !=
                {"version", "generation", "boot_id", "boot", "mono"} or
                type(record["version"]) is not int or record["version"] != 1 or
                record["boot_id"] != boot_id() or
                type(record["generation"]) not in (int, float) or
                not math.isfinite(record["generation"]) or record["generation"] <= 0 or
                any(type(record[k]) is not int or record[k] < 0 for k in ("boot", "mono"))):
            return None
        b, m = stamp[0] - record["boot"], stamp[1] - record["mono"]
        return record["generation"] if b >= 0 and m >= 0 and abs(b - m) < 50 else None
    except (OSError, ValueError, UnicodeError):
        return None


def valid_snapshot(snapshot):
    fields = {"generation", "active", "mandatory", "resetting", "configured"}
    return (isinstance(snapshot, dict) and set(snapshot) == fields and
            type(snapshot["generation"]) in (int, float) and
            math.isfinite(snapshot["generation"]) and snapshot["generation"] > 0 and
            all(type(snapshot[k]) is bool for k in fields - {"generation"}))


def watch():
    if not ft_pinlock.enabled():
        return
    # Single publisher; do not overwrite the state if another guard owns it.
    fd = os.open(ft_pinlock.STATE.with_suffix(".lock"), os.O_CREAT | os.O_RDWR | os.O_CLOEXEC | os.O_NOFOLLOW, 0o600)
    try:
        fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BlockingIOError:
        os.close(fd)
        return
    previous = None
    last = ft_pinlock.clocks()
    observer = Observer(load_proof(last))
    publish(False, last)
    def stop(_sig, _frame):
        raise SystemExit
    signal.signal(signal.SIGTERM, stop)
    signal.signal(signal.SIGINT, stop)
    try:
        while True:
            stamp = ft_pinlock.clocks()
            # A gap can conceal a wake-time PIN transition: discard historical proof.
            if not ft_pinlock.fresh(*last, *stamp):
                observer.invalidate("observation-gap-or-suspend")
                forget_proof()
                publish(False, stamp)
            last = stamp
            try:
                snap = steamui.evaluate(SNAPSHOT)
                state = observer.sample(snap)
                if not ft_pinlock.fresh(*stamp, *ft_pinlock.clocks()):
                    observer.invalidate("stale-steam-response")
                    state = "unknown"
                permit = state == "unlocked"
                if permit and observer.authenticated:
                    save_proof(observer.generation, stamp)
                else:
                    forget_proof()
                publish(permit, stamp)
                reason = observer.reason
            except (steamui.SteamUnreachable, OSError, ValueError, KeyError, TypeError):
                observer.invalidate("steam-query-failed")
                forget_proof()
                state = "unknown"
                reason = observer.reason
                publish(False, ft_pinlock.clocks())
            # Fixed reason codes only: never log raw Steam data or exception text.
            status = (state, reason)
            if status != previous:
                print(f"Steam PIN gate: {state} ({reason})", flush=True)
                previous = status
            time.sleep(0.15)
    finally:
        publish(False, ft_pinlock.clocks())
        os.close(fd)


class Observer:
    """Require observed mandatory authentication in each new Steam UI session."""

    def __init__(self, trusted_generation=None):
        self.invalidate()
        self.generation = trusted_generation
        self.authenticated = trusted_generation is not None

    def invalidate(self, reason="awaiting-steam-state"):
        self.generation = None
        self.authenticated = False
        self.saw_mandatory_lock = False
        self.reason = reason

    def sample(self, snapshot):
        if not valid_snapshot(snapshot):
            self.invalidate("invalid-steam-snapshot")
            return "unknown"
        if snapshot["generation"] != self.generation:
            self.invalidate("awaiting-mandatory-lock")
            self.generation = snapshot["generation"]
        if snapshot["resetting"]:
            self.invalidate("pin-reset-in-progress")
            return "unknown"
        if snapshot["mandatory"] and not snapshot["active"]:
            self.invalidate("inconsistent-lock-flags")
            return "unknown"
        if snapshot["active"]:
            self.authenticated = False
            self.saw_mandatory_lock = snapshot["configured"] and (self.saw_mandatory_lock or snapshot["mandatory"])
            self.reason = "steam-locked" if snapshot["mandatory"] else "cancellable-steam-prompt"
            return "locked"
        if not snapshot["configured"]:
            self.authenticated = self.saw_mandatory_lock = False
            self.reason = "steam-pin-disabled"
            return "unlocked"
        if self.saw_mandatory_lock:
            self.authenticated = True
            self.saw_mandatory_lock = False
        if not self.authenticated:
            self.reason = "awaiting-mandatory-lock"
            return "unknown"
        self.reason = "verified-steam-session"
        return "unlocked"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--seconds", type=int, default=180, choices=range(1, 601),
                        metavar="1..600", help="bounded probe duration (default: 180)")
    parser.add_argument("--watch", action="store_true", help="publish the opt-in expiring access lease")
    args = parser.parse_args()
    if args.watch:
        watch()
        return
    observer = Observer()
    previous = None
    until = time.monotonic() + args.seconds
    while time.monotonic() < until:
        try:
            status = observer.sample(steamui.evaluate(SNAPSHOT))
        except (steamui.SteamUnreachable, ValueError, KeyError, TypeError):
            observer.invalidate()
            status = "unknown"
        if status != previous:
            print(json.dumps({"state": status}), flush=True)
            previous = status
        time.sleep(0.2)


if __name__ == "__main__":
    main()
