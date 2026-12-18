"""Steam's Desktop Layout for the Steam Controller (steam_layout.py) played on the Frametop desktop.

Each report, every source the layout's action set has a group for (the face buttons, the d-pad, the
bumpers and back grips, each trigger, pad and stick) reads the controller its group's way: buttons
as they are, a trigger's soft pull and full pull, a pad as a mouse, a wheel, a d-pad or a button, a
stick as a mouse or a d-pad. What each input does is its activators' (steamctl_press.py). Action
sets change with CHANGE_PRESET and groups with mode shifts, as in Steam. Buttons Frametop's own rules
bind ("steam_controller_buttons", the Steam button always) do that instead.

Out: out(Command, 1 or 0) for keys, clicks, wheel notches and Frametop actions, and move(right,
down) in mouse counts. Pure. Users: steamctl.py.
"""
import steamctl_pads as pads
from steam_layout import Command
from steamctl_press import Press

# Each button (steamctl_report.BUTTONS) and its source and input in a layout. Steam's lower back
# grips are its plain "back" ones and the upper ones "_upper"; the controller's L4 and R4 are upper.
BUTTONS = {
    "a": ("button_diamond", "button_a"), "b": ("button_diamond", "button_b"),
    "x": ("button_diamond", "button_x"), "y": ("button_diamond", "button_y"),
    "dpad_up": ("dpad", "dpad_north"), "dpad_down": ("dpad", "dpad_south"),
    "dpad_right": ("dpad", "dpad_east"), "dpad_left": ("dpad", "dpad_west"),
    "view": ("switch", "button_escape"), "menu": ("switch", "button_menu"),
    "l1": ("switch", "left_bumper"), "r1": ("switch", "right_bumper"),
    "l4": ("switch", "button_back_left_upper"), "l5": ("switch", "button_back_left"),
    "r4": ("switch", "button_back_right_upper"), "r5": ("switch", "button_back_right"),
}
PADS = {"left_trackpad": ("left", "left_pad"), "right_trackpad": ("right", "right_pad")}
STICKS = {"joystick": ("left_stick", "l3"), "right_joystick": ("right_stick", "r3")}
TRIGGERS = {"left_trigger": ("left_trigger", "l2"), "right_trigger": ("right_trigger", "r2")}
SOURCES = (*dict.fromkeys(s for s, _ in BUTTONS.values()), *TRIGGERS, *PADS, *STICKS)
STEAM_NAMES = {**{n: i for n, (_, i) in BUTTONS.items()}, "l2": "left_trigger", "r2": "right_trigger",
               "l3": "joystick", "r3": "right_joystick", "left_pad": "left_trackpad", "right_pad": "right_trackpad"}
TRIGGER_FULL = 32000  # a trigger's full pull, its "click"
LINEAR_STEP = 5000  # pad units a swiped wheel's notch


def _num(settings, key, default):
    try:
        return float(settings.get(key, default))
    except ValueError:
        return float(default)


class Desk:
    def __init__(self, layout, out, move, log=lambda line: None, speed=1.0, overrides=None):
        self.layout, self.out, self.move, self.log = layout, out, move, log
        self.speed = speed  # Frametop's trim on the layout's sensitivity
        self.pad = {}  # its pads' tuning as a mouse: steamctl_pads.PadPointer's land, guard and smooth
        self.overrides = dict(overrides or {})  # button -> Frametop action
        self.preset = 0
        self.shifts = {}  # source -> group id, while a mode shift's binding is held
        self.presses = {}  # (group id, input) -> Press, for the inputs read last report
        self.tools = {}  # (group id, source) -> its pointer, wheel or stick mouse
        self.held = frozenset()
        self.waiting = frozenset()  # held through an action set change: theirs once let go
        self.actions = {}  # button -> the Frametop action it holds down
        self.told = set()

    def chord_held(self, button):
        b = button.lower()
        return any(b in (name, STEAM_NAMES.get(name)) for name in self.held)

    def feed(self, state, down, now):
        """One report: the parsed state and the buttons down (steamctl_report.State.pressed)."""
        self.waiting &= down
        self.held = down
        for name in sorted(set(self.actions) - down):
            self.out(Command("action", self.actions.pop(name)), 0)
        for name in sorted(down - set(self.actions) - self.waiting):
            if name in self.overrides:
                self.actions[name] = self.overrides[name]
                self.out(Command("action", self.actions[name]), 1)
        steam_down = down - set(self.overrides) - self.waiting
        events, live, tools = [], {}, set()
        for source in SOURCES:
            group = self.layout.group(self.preset, source, self.shifts)
            if group is None:
                continue
            for name, value in self.read(source, group, state, steam_down, now, events, tools).items():
                press = live[(group.id, name)] = self.presses.get((group.id, name)) or \
                    Press(group.inputs.get(name, ()), self.chord_held)
                events += press.feed(value, now)
        for key in set(self.presses) - set(live):
            events += self.presses[key].release(now)
        self.presses = live
        self.tools = {k: v for k, v in self.tools.items() if k in tools}
        self.play(events, now)

    def tick(self, now):
        """A report with nothing new: only what time does (long presses, turbo, delays)."""
        events = []
        for press in self.presses.values():
            if press.down or press.queue:
                events += press.tick(now)
        if events:
            self.play(events, now)

    def play(self, events, now):
        preset = None
        for cmd, value in events:
            if cmd.kind == "preset":
                preset = cmd.arg - 1 if value and 0 < cmd.arg <= len(self.layout.presets) else preset
            elif cmd.kind == "shift":
                source, gid = cmd.arg
                if value:
                    self.shifts[source] = gid
                elif self.shifts.get(source) == gid:
                    del self.shifts[source]
            elif cmd.kind != "wheel" or value:
                self.out(cmd, value)
        if preset is not None and preset != self.preset:
            self.release(now, keep_actions=True)
            self.preset = preset
            self.waiting = self.held
            self.log(f"Steam Controller: action set {self.layout.presets[preset].title or preset + 1}")

    def tap(self, group, name, times, now, events):
        press = Press(group.inputs.get(name, ()), self.chord_held)
        for _ in range(times):
            events += press.feed(True, now) + press.feed(False, now)

    def tool(self, group, source, make, tools):
        tools.add((group.id, source))
        if (group.id, source) not in self.tools:
            self.tools[(group.id, source)] = make()
        return self.tools[(group.id, source)]

    def wheel(self, group, source, x, y, touched, still, now, events, tools):
        kind = int(_num(group.settings, "scroll_type", 0))
        step = max(5.0, min(90.0, _num(group.settings, "scroll_angle", 160) / 10)) if kind == 0 else LINEAR_STEP
        wheel = self.tool(group, source, lambda: pads.PadWheel(kind, step, group.settings.get("scroll_invert") == "1"), tools)
        n = wheel.feed(x, y, touched, still)
        if n:
            self.tap(group, "scroll_clockwise" if n > 0 else "scroll_counterclockwise", abs(n), now, events)

    def read(self, source, group, state, down, now, events, tools):
        """{input: down} for the group's buttons, and its pointer and wheel output on the way."""
        mode, settings = group.mode, group.settings
        if source in TRIGGERS:
            pull, name = TRIGGERS[source]
            return {"edge": name in down, "click": getattr(state, pull) >= TRIGGER_FULL}
        if source in PADS:
            side, name = PADS[source]
            pad, clicked = getattr(state, side), name in down
            inputs = {"click": clicked, "touch": pad.touched}
            if mode == "absolute_mouse":
                pointer = self.tool(group, source, pads.PadPointer, tools)
                pointer.speed = self.speed * _num(settings, "sensitivity", 100) / 100
                for key, value in self.pad.items():
                    setattr(pointer, key, value)
                right, under = pointer.feed(pad, clicked)
                if right or under:
                    self.move(right, under)
            elif mode == "scrollwheel":
                self.wheel(group, source, pad.x, pad.y, pad.touched, clicked or pad.pressure >= pads.FIRM, now, events, tools)
            elif mode == "dpad":
                live = pad.touched and (clicked or settings.get("requires_click", "1") == "0")
                inputs |= self.dpad(pads.directions(pad.x, pad.y, _num(settings, "deadzone", 5000),
                                                    settings.get("overlap", "1") not in ("0", "false")) if live else ())
            elif mode in ("mouse_joystick", "joystick_mouse"):
                self.stick_mouse(group, source, pad.x, pad.y, pad.touched, tools)
            else:
                self.skip(source, mode)
            return inputs
        if source in STICKS:
            side, name = STICKS[source]
            stick = getattr(state, side)
            inputs = {"click": name in down}
            if mode == "dpad":
                inputs |= self.dpad(pads.directions(stick.x, stick.y, _num(settings, "deadzone", 8000),
                                                    settings.get("overlap", "1") not in ("0", "false")))
            elif mode in ("joystick_mouse", "mouse_joystick"):
                self.stick_mouse(group, source, stick.x, stick.y, True, tools)
            elif mode == "scrollwheel":
                far = (stick.x ** 2 + stick.y ** 2) ** 0.5 > pads.WHEEL_CENTRE
                self.wheel(group, source, stick.x, stick.y, far, False, now, events, tools)
            else:
                self.skip(source, mode)
            return inputs
        return {i: n in down for n, (s, i) in BUTTONS.items() if s == source}

    @staticmethod
    def dpad(directions):
        return {d: d in directions for d in ("dpad_north", "dpad_south", "dpad_east", "dpad_west")}

    def stick_mouse(self, group, source, x, y, active, tools):
        mouse = self.tool(group, source, pads.StickMouse, tools)
        mouse.speed = self.speed * _num(group.settings, "sensitivity", 100) / 100
        right, under = mouse.feed(x, y, active)
        if right or under:
            self.move(right, under)

    def skip(self, source, mode):
        if mode not in ("joystick_move", "joystick_camera", "single_button", "") and (source, mode) not in self.told:
            self.told.add((source, mode))
            self.log(f"Steam Controller: the layout's {mode.replace('_', ' ')} on {source.replace('_', ' ')} "
                     f"does nothing on the desktop (its click still works)")

    def release(self, now, keep_actions=False):
        """Everything held comes up (the controller went, or the action set changed)."""
        events = []
        for press in self.presses.values():
            events += press.release(now)
        self.presses, self.tools, self.shifts = {}, {}, {}
        for cmd, value in events:
            if cmd.kind not in ("preset", "shift", "wheel"):
                self.out(cmd, value)
        if not keep_actions:
            for name in sorted(self.actions):
                self.out(Command("action", self.actions.pop(name)), 0)
