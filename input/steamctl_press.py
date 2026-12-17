"""One Steam Controller input's activators played the way Steam Input does (steam_layout.Activator).

Each press can fire several activators: a regular ("full") or soft press holds its bindings while the
input is held (or toggles them, or repeats them as turbo), a long press once it's been held long
enough (and lets go of a regular press it interrupts), a double press on the second press soon after
a first, a start press taps its bindings as the press starts and a release press as it ends, and a
chorded press only while its chord button is held, instead of the rest. Bindings go down in their
order and come up the other way, each after its start or end delay.

Steam's settings are in milliseconds; where a layout leaves one out, these are the defaults. Pure:
events out as (Command, 1 or 0). Users: steamctl_desk.py.
"""
LONG_MS, DOUBLE_MS, TURBO_MS = 600, 300, 100


def _ms(settings, key, default):
    try:
        return max(0.0, float(settings.get(key, default))) / 1000
    except ValueError:
        return default / 1000


class Press:
    def __init__(self, activators, chord_held=lambda button: False):
        """chord_held(name): whether the chord button a chorded press names (Steam's name, as in
        its "chord_button" setting) is held."""
        self.acts = tuple(activators)
        self.chord_held = chord_held
        self.down = False
        self.since = 0.0
        self.last_press = None
        self.on = set()  # activators whose bindings are down (indexes)
        self.toggled = set()
        self.long_done = False
        self.chorded = False  # this press is a chord's: the others sit it out
        self.turbo = {}  # index -> when it next repeats
        self.queue = []  # (when, order, command, value)
        self.order = 0

    def _put(self, i, value, now, out):
        act = self.acts[i]
        delay = _ms(act.settings, "delay_start" if value else "delay_end", 0)
        commands = act.commands if value else act.commands[::-1]
        for cmd in commands:
            if delay:
                self.order += 1
                self.queue.append((now + delay, self.order, cmd, value))
            else:
                out.append((cmd, value))
        (self.on.add if value else self.on.discard)(i)

    def _tap(self, i, now, out):
        self._put(i, 1, now, out)
        self._put(i, 0, now, out)

    def feed(self, down, now):
        """The input is down or not now. The events that fire."""
        out = []
        if down and not self.down:
            self._pressed(now, out)
        elif self.down and not down:
            self._released(now, out)
        self.down = down
        out += self.tick(now)
        return out

    def _pressed(self, now, out):
        self.since, self.long_done, self.chorded = now, False, False
        first, doubled = self.last_press, False
        chords = [i for i, a in enumerate(self.acts) if a.kind == "chord" and self.chord_held(a.settings.get("chord_button", ""))]
        for i in chords:
            self._put(i, 1, now, out)
            self.chorded = True
        if self.chorded:
            return
        for i, act in enumerate(self.acts):
            if act.kind in ("full", "soft"):
                if act.settings.get("toggle") == "1":
                    self._put(i, 0 if i in self.toggled else 1, now, out)
                    self.toggled ^= {i}
                else:
                    self._put(i, 1, now, out)
                    if act.settings.get("hold_repeats") == "1":
                        self.turbo[i] = now + _ms(act.settings, "repeat_rate", TURBO_MS)
            elif act.kind == "start":
                self._tap(i, now, out)
            elif act.kind == "double" and first is not None \
                    and now - first <= _ms(act.settings, "double_tap_time", DOUBLE_MS):
                self._put(i, 1, now, out)
                doubled = True
        self.last_press = None if doubled else now  # (a double's second press starts no new one)

    def _released(self, now, out):
        self.turbo.clear()
        for i, act in enumerate(self.acts):
            if i in self.on and not (act.kind in ("full", "soft") and act.settings.get("toggle") == "1"):
                self._put(i, 0, now, out)
            if act.kind == "release" and not self.chorded:
                self._tap(i, now, out)

    def tick(self, now):
        """Long presses, turbo and delayed bindings that are due."""
        out = []
        if self.down and not self.chorded and not self.long_done:
            for i, act in enumerate(self.acts):
                if act.kind == "long" and now - self.since >= _ms(act.settings, "long_press_time", LONG_MS):
                    self.long_done = True
                    for j, other in enumerate(self.acts):
                        if (j in self.on and other.kind in ("full", "soft") and other.settings.get("toggle") != "1"
                                and other.settings.get("interruptable", "1") != "0"):
                            self._put(j, 0, now, out)
                            self.turbo.pop(j, None)
                    self._put(i, 1, now, out)
        for i, due in list(self.turbo.items()):
            if now >= due:
                self._put(i, 0, now, out)
                self._put(i, 1, now, out)
                self.turbo[i] = now + _ms(self.acts[i].settings, "repeat_rate", TURBO_MS)
        if self.queue:
            self.queue.sort()
            while self.queue and self.queue[0][0] <= now:
                _, _, cmd, value = self.queue.pop(0)
                out.append((cmd, value))
        return out

    def release(self, now):
        """Everything this input holds comes up now (toggles and delays too)."""
        out = [(cmd, value) for _, _, cmd, value in sorted(self.queue)]
        self.queue.clear()
        self.turbo.clear()
        for i in sorted(self.on):
            out += [(cmd, 0) for cmd in self.acts[i].commands[::-1]]
        self.on.clear()
        self.toggled.clear()
        self.down = False
        self.last_press = None
        return out
