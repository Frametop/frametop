"""When a stalled desktop is told, and what to do about it (session/ft-plasmawatch).

The desktop froze for people now and then (user, 2026-12-09: "the persistent desktop
environment freezing issue"). In one report Plasma's shell didn't answer a D-Bus call for 10 s
while KWin did (aard's, 18:34), and nothing in the logs said when it began or what it waited
on. ft-plasmawatch asks plasmashell and KWin something only their main thread answers, every
few seconds. Stall says, for each answer or missed one, what to do: note the threads when one
goes quiet, again while it stays quiet, and say when it's back. plasmashell is started again
after a minute without an answer (its panels and wallpaper come back; windows are KWin's and
stay), at most a few times in ten minutes; KWin is only watched, since ending it ends every window.

No D-Bus or /proc here: session/tests/test_plasmawatch.py.
"""


class Stall:
    """One program's answers. Each method returns the actions for the caller, in order:
    ("note", text) to log, ("snapshot",) to log its threads, ("restart",) to start it again."""

    def __init__(self, name, restart_after=60.0, renote_every=20.0, max_restarts=3, window=600.0,
                 can_restart=True):
        self.name = name
        self.restart_after, self.renote_every = restart_after, renote_every
        self.max_restarts, self.window, self.can_restart = max_restarts, window, can_restart
        self.since = None          # when it first missed an answer, this stall
        self.noted = None          # when its threads were last noted
        self.restarted = None      # when it was last started again, this stall
        self.restarts = []         # when it was started again, the last `window` seconds

    def answered(self, now):
        if self.since is None:
            return []
        took = now - self.since
        self.since = self.noted = self.restarted = None
        return [("note", f"{self.name} answers again, after {took:.0f} s")]

    def gone(self, now):
        """It isn't on the bus (starting, or started again): no stall, nothing to ask."""
        self.since = self.noted = None
        return []

    def missed(self, now):
        acts = []
        if self.since is None:
            self.since = self.noted = now
            return [("note", f"{self.name} stopped answering"), ("snapshot",)]
        stalled = now - self.since
        if now - self.noted >= self.renote_every:
            self.noted = now
            acts += [("note", f"{self.name} still not answering after {stalled:.0f} s"), ("snapshot",)]
        if not self.can_restart or stalled < self.restart_after:
            return acts
        if self.restarted is not None and now - self.restarted < self.restart_after:
            return acts
        self.restarts = [t for t in self.restarts if now - t < self.window]
        if len(self.restarts) >= self.max_restarts:
            if self.restarted != -1:
                acts.append(("note", f"{self.name}: started again {len(self.restarts)} times in "
                                      f"{self.window / 60:.0f} minutes; leaving it"))
                self.restarted = -1
            return acts
        self.restarts.append(now)
        self.restarted = now
        return acts + [("note", f"{self.name}: no answer for {stalled:.0f} s, starting it again"), ("restart",)]


def threads_line(before, after, secs, ticks=100):
    """A program's threads, from two readings `secs` apart ({tid: (name, state, wchan, cpu ticks)}):
    the main one (the lowest tid) first, then any not sleeping normally, with the CPU each used."""
    if not after:
        return "no threads (gone)"
    main = min(after)
    parts = []
    for tid in sorted(after):
        name, state, wchan, cpu = after[tid]
        used = (cpu - before[tid][3]) / ticks if tid in before else None
        if tid != main and state == "S" and not used:
            continue
        busy = f" {100 * used / secs:.0f}% cpu" if used is not None and secs > 0 else ""
        parts.append(f"{'main ' if tid == main else ''}{tid} {name}: {state} {wchan or '-'}{busy}")
    return "; ".join(parts)
