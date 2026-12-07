"""Keeping a floating window fitted to its spare output (docs/floating-windows.md, "Staying fitted").

ft-floatd asks KWin for a spare's scale and ft-screens for its size, and both can come out other than
asked: KWin turned the spare outputs off and on again as the session started, moved the windows on
them to the screen and ft-floatd took that for docking (the window came back later at the screen's
scale, not its own: user, 2026-12-07: "the konsole is mismatched and not fitted to it's frametop size
bounds"), and a spare's size asked for at one scale came out at another's. A floating window leaves
its spare docked only when ft-floatd's dock sent it; KWin moving it is put back (ft_floatd.restore).
These are the rules for noticing what's off; ft_floatd.py does the asking and the fixing.
"""

SETTLE_MS = 1000      # a floating window's fit is checked once it has stood this long
MAX_FIXES = 3         # fixes in a row before ft-floatd logs that it can't fit it and stops trying
MAX_RESTORES = 3      # times a window KWin moved off its spare goes back on it, per RESTORE_SECONDS
RESTORE_SECONDS = 60
SCALE_SLACK = 0.01


def misfit(want_size, got_size, want_scale, got_scale):
    """What's off between what ft-floatd asked for a spare and what it has: [] when it fits, else
    "size" and/or "scale". A size or scale not known yet (None) isn't off."""
    off = []
    if want_size and got_size and tuple(want_size) != tuple(got_size):
        off.append("size")
    if want_scale and got_scale and abs(want_scale - got_scale) > SCALE_SLACK:
        off.append("scale")
    return off


def may_restore(times, now):
    """Whether a window KWin moved off its spare may go back on it again (times: when it went back
    before). A spare that keeps going off isn't fought: after MAX_RESTORES in RESTORE_SECONDS the
    window stays where KWin put it, docked."""
    return sum(1 for t in times if now - t < RESTORE_SECONDS) < MAX_RESTORES
