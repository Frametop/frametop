"""Keeping a floating window fitted to its spare output (docs/floating-windows.md, "Staying fitted").

ft-floatd asks KWin for a spare's scale and ft-screens for its size, and both can come out other than
asked: KWin turned the spare outputs off and on again as the session started, moved the windows on
them to the screen and ft-floatd took that for docking (the window came back later at the screen's
scale, not its own: user, 2026-12-07: "the konsole is mismatched and not fitted to it's frametop size
bounds"), and a spare's size asked for at one scale came out at another's. A floating window leaves
its spare docked only when ft-floatd's dock sent it; KWin moving it is put back (Fitter.restore).
These are the rules for noticing what's off; Fitter does the asking and the fixing, through ft_floatd.py's daemon.
"""
import math
import time

SETTLE_MS = 1000      # a floating window's fit is checked once it has stood this long
MAX_FIXES = 3         # fixes in a row before ft-floatd logs that it can't fit it and stops trying
MAX_RESTORES = 3      # times a window KWin moved off its spare goes back on it, per RESTORE_SECONDS
RESTORE_SECONDS = 60
SCALE_SLACK = 0.01
PLACED_SECONDS = 5    # this long after ft-floatd puts a window on its spare, its size is the one put
DOCK_SECONDS = 5      # this long after dock sends a window to a screen, its leaving its spare is docking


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


def size_off(placed, got, slack):
    """Whether a window isn't at the size it was put at (placed, pixels) but at another (got). slack: a
    size asked in pixels comes out rounded to whole logical pixels."""
    return bool(placed and got and (abs(placed[0] - got[0]) > slack or abs(placed[1] - got[1]) > slack))


def resized_early(placed, got, until, now, slack):
    """Whether a window just put on its spare isn't at the size it was put at (size_off): KWin fits a
    window to its output, and a spare not yet at its size made Konsole 720x480 (2026-12-07). Only until
    `until`: after that a size is the user's or the app's."""
    return now < until and size_off(placed, got, slack)


class Fitter:
    """Keeps each floating window fitted to its spare: checks it once it has stood still and asks again for
    what's off, puts a window on its spare once the spare has its size, and puts one KWin moved off back.
    The daemon (d) gives the floating windows (floats), the margin, ft-screens (screens), set_size, sized,
    rescaled, follow and command; kscreen runs kscreen-doctor and whole is ft_floatd.whole."""

    def __init__(self, d, log, kscreen, whole, timeout_add, source_remove):
        self.d, self.log, self.kscreen, self.whole = d, log, kscreen, whole
        self.timeout_add, self.source_remove = timeout_add, source_remove

    def soon(self, f):
        """Check its spare's size and scale once it has stood still (SETTLE_MS)."""
        if f.checking:
            self.source_remove(f.checking)

        def check():
            f.checking = 0
            if self.d.floats.get(f.id) is f:
                self.check(f)
            return False
        f.checking = self.timeout_add(SETTLE_MS, check)

    def early(self, f, got=None):
        """Whether KWin fitted the window to its spare before the spare had its size (resized_early). got: its
        size in pixels, else its frame's."""
        return resized_early(f.placed, got or self.frame_size(f), f.placed_until, time.monotonic(), math.ceil(f.scale))

    def frame_size(self, f):
        return (round(f.frame["w"] * f.scale), round(f.frame["h"] * f.scale)) if f.frame else None

    def toplevel_size(self, slot):
        """The spare's size in pixels as ft-screens has it from KWin, or None."""
        for line in self.d.screens.ask("toplevels", quiet=True).splitlines()[1:]:
            words = line.split()
            if len(words) >= 2 and words[0] == str(slot.index) and "x" in words[1]:
                w, _, h = words[1].partition("x")
                if w.isdigit() and h.isdigit():
                    return int(w), int(h)
        return None

    def check(self, f):
        """Its spare as asked: the size ft-floatd asked ft-screens for, the window's scale in KWin, and the
        window at the size it was put on at. Off: asked again, at most MAX_FIXES times in a row, and logged."""
        d, slot = self.d, f.slot
        if f.full or f.resizing or slot.window is not f:
            return
        if (f.placed and time.monotonic() >= f.placed_until
                and size_off(f.placed, self.frame_size(f), math.ceil(f.scale))):
            # (still at it: placed stays, for restore. KWin shrinks a window as it turns its spare off)
            self.accept(f)
            self.soon(f)
            return
        off = misfit(slot.size, self.toplevel_size(slot), f.scale, f.kwin_scale)
        if self.early(f):
            off.append("window")
        if not off:
            f.fixes = 0
            return
        if f.fixes >= MAX_FIXES:
            if f.fixes == MAX_FIXES:
                self.log(f"{f.id[:9]} can't fit {slot.output}: its {' and '.join(off)} stays off")
                f.fixes += 1
                if "window" in off:
                    self.accept(f)
            return
        f.fixes += 1
        self.log(f"{f.id[:9]} {slot.output}'s {' and '.join(off)} isn't as asked ({slot.size}, scale {f.scale:g}; "
                 f"KWin has scale {f.kwin_scale}): asking again")
        if "scale" in off:
            slot.kscale = f.kwin_scale or slot.kscale
            self.kscreen(f"output.{slot.output}.scale.{f.scale:g}")
            d.screens.ask(f"scale {slot.index} {f.scale:g}")
            d.rescaled(slot, f.scale)
        if "size" in off:
            want, slot.want = slot.want, None
            d.set_size(slot, want or slot.size, self.whole(slot.kscale, f.scale))
        if "window" in off:
            m, s = d.margin, f.scale
            want = (f.placed[0] + 2 * m, f.placed[1] + 2 * m)
            if not slot.size or slot.size[0] < want[0] or slot.size[1] < want[1]:   # (shrunk since)
                slot.want = None
                d.set_size(slot, want, self.whole(slot.kscale, s))
            d.sized(slot, slot.size)   # (KWin fits a window to its output: the spare's size first)
            d.command(cmd="geometry", id=f.id, x=slot.pos[0] + m / s, y=slot.pos[1] + m / s,
                      w=f.placed[0] / s, h=f.placed[1] / s)
        self.soon(f)

    def accept(self, f):
        """The size it came out at is the app's from now on (PLACED_SECONDS passed, or it wouldn't fit): no
        longer put back at the size it was put on at, and its spare follows it. Its last report may be KWin's
        early fit filling the spare: that isn't going full screen."""
        f.placed, f.fixes = None, 0   # (the spare's new size gets its own tries)
        if f.last:
            f.unfull_until = time.monotonic() + 1.0
            self.d.follow(f, f.last)

    def put_on(self, f, pixels):
        """The window onto its spare at pixels (its size), once the spare has its size: KWin fits a
        window to its output, and placed while the spare was still small Konsole came out 720x480
        (2026-12-07). check puts it right if it comes out another size anyway."""
        d, slot, s, m = self.d, f.slot, f.scale, self.d.margin
        if getattr(slot, "size", None):
            d.sized(slot, slot.size)
        f.placed, f.placed_until = tuple(pixels), time.monotonic() + PLACED_SECONDS
        d.command(cmd="place", id=f.id, output=slot.output, x=slot.pos[0] + m / s, y=slot.pos[1] + m / s,
                  w=pixels[0] / s, h=pixels[1] / s, onAllDesktops=True)
        self.soon(f)

    def docked(self, f):
        """dock sent it to a screen: its leaving its spare for the next DOCK_SECONDS is docking."""
        f.docking_until = time.monotonic() + DOCK_SECONDS

    def restore(self, f, ev):
        """A floating window left its spare without being docked (KWin moved it: the session's start turned
        the spares off and on): the spare on again, as it was, and the window back on it, at its size and
        scale. False when dock sent it, or it has gone back too often."""
        now = time.monotonic()
        if now < f.docking_until or not may_restore(f.restores, now):
            return False
        f.restores = [t for t in f.restores if now - t < RESTORE_SECONDS] + [now]
        d, slot, s, m = self.d, f.slot, f.scale, self.d.margin
        # at the size it was put on at, unless the user has sized it since: KWin shrinks a window to its
        # spare's starting size as it turns the spare off (Konsole to 720x480, 2026-12-07)
        w, h = f.placed or f.normal or (round(ev["frame"]["w"] * s), round(ev["frame"]["h"] * s))
        self.log(f"{f.id[:9]} was moved off {slot.output} without docking: back onto it, {w}x{h} px, scale {s:g}")
        slot.want = None
        d.set_size(slot, (w + 2 * m, h + 2 * m), self.whole(slot.kscale, s))
        self.kscreen(f"output.{slot.output}.enable", f"output.{slot.output}.scale.{s:g}",
                     f"output.{slot.output}.position.{slot.pos[0]},{slot.pos[1]}")
        d.screens.ask(f"scale {slot.index} {s:g}")
        d.rescaled(slot, s, always=True)
        self.put_on(f, (w, h))
        return True
