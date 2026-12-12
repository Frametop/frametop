"""The needs-reboot marker: a session that needs recovery (framenpu's RecoveryRequired) leaves the DSP for a reboot,
and ft-npud says so in its run dir, where ft-hands (hands/track/npuserver.cpp) and Frametop Settings
(hands/handsnpu.py) look. The unit keeps the run dir between its restarts (RuntimeDirectoryPreserve=restart), and
/run goes with the reboot.

Each start with the marker there checks the DSP read-only first and exits at once while it still needs the
reboot, so the unit's restarts stay cheap. One that finds the DSP sound goes on, but the marker stays until its
self-test has passed: a DSP that looks sound and still can't run a job keeps saying it needs the reboot."""
import os, time

NEEDS_REBOOT = 'needs-reboot'    # the marker's name in the run dir; its one line: when, and why


def write(marker, why, log):
    """the session needs recovery: say so, for the rest of the boot. Never through a link (the run dir is root's,
    and checked: trust.run_dir_untrusted)"""
    try:
        fd = os.open(marker, os.O_WRONLY | os.O_CREAT | os.O_TRUNC | os.O_NOFOLLOW, 0o644)
        with os.fdopen(fd, 'w') as f:
            f.write('%s %s\n' % (time.strftime('%FT%T%z'), why))
    except OSError as e:
        log('could not write %s: %s' % (marker, e))
    log('the DSP needs a reboot: %s' % why)


def recheck(marker, unsound, log):
    """-> whether a marker from an earlier start waits for this one's self-test (clear). unsound() -> why the DSP
    still needs the reboot, or None; while it does, SystemExit(1)"""
    if not marker.exists():
        return False
    why = unsound()
    if why:
        log('the DSP still needs a reboot (%s); hand tracking uses the CPU until then' % why)
        raise SystemExit(1)
    log('the DSP looks sound again: trying it')
    return True


def clear(marker, log):
    """a start's self-test passed: the DSP needs no reboot"""
    marker.unlink(missing_ok=True)
    log('the DSP is sound again')
