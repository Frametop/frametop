#!/usr/bin/env python3
"""Offline test of Steam's Desktop Layout played on the Frametop desktop: reading Steam's .vdf files
(input/steam_vdf.py, steam_layout.py), the activators (steamctl_press.py) and the controller's
buttons, pads, triggers and sticks through a layout (steamctl_desk.py). The layout below has the
shapes of one Steam saved for a real 2026 Steam Controller (2026-12-17). No Steam, no controller.

  input/test/steam-layout-test.py
"""
import math
import os
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, ".."))
import steam_layout  # noqa: E402
import steam_vdf  # noqa: E402
import steamctl_desk  # noqa: E402
import steamctl_report as report  # noqa: E402
from steam_layout import Activator, Command  # noqa: E402
from steamctl_press import Press  # noqa: E402

failures = []


def check(label, got, want):
    ok = got == want
    print(("ok    " if ok else "FAIL  ") + label + ("" if ok else f": got {got!r}, want {want!r}"), flush=True)
    if not ok:
        failures.append(label)


# --- the file format ------------------------------------------------------------------------------
top = steam_vdf.parse('"a" { "b" "1" // a comment\n "b" "2" "c" { "d" "say \\"hi\\"" } bare word }')
check("repeated keys kept in order", steam_vdf.every(top[0][1], "B"), ["1", "2"])
check("escapes and bare words", (steam_vdf.get(steam_vdf.get(top[0][1], "c"), "d"), steam_vdf.get(top[0][1], "bare")),
      ('say "hi"', "word"))
check("a block that never closes ends with the text", steam_vdf.parse('"a" { "b" "1"'), [("a", [("b", "1")])])


def binds(*lines, kind="Full_Press", settings=""):
    body = " ".join(f'"binding" "{line}"' for line in lines)
    return f'"activators" {{ "{kind}" {{ "bindings" {{ {body} }} "settings" {{ {settings} }} }} }}'


LAYOUT = f'''
"controller_mappings"
{{
  "version" "3" "revision" "37" "title" "Desktop Configuration"
  "actions" {{ "Default" {{ "title" "Desktop" }} "Preset_1000001" {{ "title" "Gamepad" }} }}
  "group" {{ "id" "0" "mode" "four_buttons" "inputs" {{
    "button_a" {{ {binds("key_press RETURN, , ")} }}
    "button_y" {{ {binds("key_press LEFT_SHIFT, Superwhisper, , ", "key_press LEFT_ALT, Superwhisper, , ", "key_press L, Superwhisper, , ")} }}
    "button_B" {{ "activators" {{
      "Full_Press" {{ "bindings" {{ "binding" "key_press ESCAPE" }} }}
      "Long_Press" {{ "bindings" {{ "binding" "controller_action CHANGE_PRESET 2 1 1" }} }} }} }}
    "button_x" {{ "activators" {{
      "Chorded_Press" {{ "bindings" {{ "binding" "key_press Z" }} "settings" {{ "chord_button" "left_bumper" }} }}
      "Full_Press" {{ "bindings" {{ "binding" "key_press X" }} }} }} }} }} }}
  "group" {{ "id" "1" "mode" "switches" "inputs" {{
    "left_bumper" {{ {binds("mode_shift right_trackpad 4")} }}
    "right_bumper" {{ {binds("key_press LEFT_CONTROL", settings='"toggle" "1"')} }}
    "button_back_left_upper" {{ {binds("key_press PAGE_UP", settings='"hold_repeats" "1" "repeat_rate" "50"')} }}
    "button_back_left" {{ {binds("key_press PAGE_DOWN", kind="Double_Press")} }}
    "button_back_right" {{ {binds("key_press H", kind="Start_Press")} {binds("key_press J", kind="Release_Press")} }}
    "button_back_right_upper" {{ {binds("key_press K", settings='"delay_start" "100" "delay_end" "100"')} }}
    "button_escape" {{ {binds("xinput_button START")} }} }} }}
  "group" {{ "id" "2" "mode" "absolute_mouse" "inputs" {{ "click" {{ {binds("mouse_button LEFT", kind="Soft_Press")} }} }}
    "settings" {{ "sensitivity" "200" }} }}
  "group" {{ "id" "3" "mode" "scrollwheel" "inputs" {{
    "scroll_clockwise" {{ {binds("mouse_wheel SCROLL_DOWN")} }}
    "scroll_counterclockwise" {{ {binds("mouse_wheel SCROLL_UP")} }} }} "settings" {{ "scroll_angle" "160" }} }}
  "group" {{ "id" "4" "mode" "dpad" "inputs" {{
    "dpad_north" {{ {binds("key_press UP_ARROW")} }} "dpad_east" {{ {binds("key_press RIGHT_ARROW")} }} }}
    "settings" {{ "requires_click" "0" }} }}
  "group" {{ "id" "5" "mode" "trigger" "inputs" {{
    "edge" {{ {binds("mouse_button RIGHT")} }} "click" {{ {binds("key_press F")} }} }} }}
  "group" {{ "id" "6" "mode" "joystick_mouse" "inputs" {{ "click" {{ {binds("mouse_button MIDDLE")} }} }} }}
  "group" {{ "id" "7" "mode" "radial_menu" }}
  "group" {{ "id" "8" "mode" "four_buttons" "inputs" {{ "button_a" {{ {binds("xinput_button A")} }} }} }}
  "group" {{ "id" "9" "mode" "switches" "inputs" {{
    "button_back_left_upper" {{ "activators" {{ "Long_Press" {{ "bindings" {{ "binding" "controller_action CHANGE_PRESET 1 1 1" }} }} }} }} }} }}
  "preset" {{ "id" "0" "name" "Default" "group_source_bindings" {{
    "0" "button_diamond active" "1" "switch active" "2" "right_trackpad active" "3" "left_trackpad active"
    "4" "right_trackpad inactive" "5" "left_trigger active" "6" "right_joystick active" "7" "joystick active" }} }}
  "preset" {{ "id" "1" "name" "Preset_1000001" "group_source_bindings" {{ "8" "button_diamond active" "9" "switch active" }} }}
}}
'''
layout = steam_layout.parse(LAYOUT)
check("its action sets, by title", [p.title for p in layout.presets], ["Desktop", "Gamepad"])
check("an inactive group is a mode shift's, not the source's", layout.presets[0].sources["right_trackpad"], "2")
check("gamepad bindings are counted, not kept", layout.skipped["gamepad bindings"], 2)
check("a macro's keys in order", [c.arg for c in layout.groups["0"].inputs["button_y"][0].commands], [42, 56, 38])
check("input names are lowered, as Steam's are mixed", "button_b" in layout.groups["0"].inputs, True)
built_in = steam_layout.parse(steam_layout.BUILT_IN)
check("Frametop's default layout reads, with nothing skipped", (len(built_in.groups), built_in.skipped), (6, {}))
try:
    steam_layout.parse('"something_else" { }')
    check("not a layout: refused", False, True)
except ValueError:
    check("not a layout: refused", True, True)

# --- activators ----------------------------------------------------------------------------------
K = lambda code: Command("key", code)  # noqa: E731


def act(kind, *codes, **settings):
    return Activator(kind, tuple(K(c) for c in codes), {k: str(v) for k, v in settings.items()})


p = Press([act("full", 1), act("long", 2)])
check("regular press: at once", p.feed(True, 0.0), [(K(1), 1)])
check("long press: when held long enough, and the regular one lets go", p.feed(True, 0.61), [(K(1), 0), (K(2), 1)])
check("...then up on release", p.feed(False, 0.7), [(K(2), 0)])
p = Press([act("full", 1, interruptable=0), act("long", 2)])
p.feed(True, 0.0)
check("one that can't be interrupted stays down", p.feed(True, 0.61), [(K(2), 1)])
p = Press([act("full", 1, toggle=1)])
check("toggle: the first press holds it", (p.feed(True, 0.0), p.feed(False, 0.1)), ([(K(1), 1)], []))
check("...the second lets go", p.feed(True, 0.2), [(K(1), 0)])
p = Press([act("double", 3)])
p.feed(True, 0.0), p.feed(False, 0.05)
check("double press: on the second, soon after", p.feed(True, 0.2), [(K(3), 1)])
p.feed(False, 0.25)
check("...and a third starts over", p.feed(True, 0.3), [])
p = Press([act("double", 3)])
p.feed(True, 0.0), p.feed(False, 0.05)
check("...too late is a first press again", p.feed(True, 0.5), [])
p = Press([act("start", 4), act("release", 5)])
check("start and release presses tap", (p.feed(True, 0.0), p.feed(False, 0.1)),
      ([(K(4), 1), (K(4), 0)], [(K(5), 1), (K(5), 0)]))
p = Press([act("full", 6, hold_repeats=1, repeat_rate=50)])
p.feed(True, 0.0)
check("turbo repeats while held", [p.feed(True, t / 100) for t in (3, 5)], [[], [(K(6), 0), (K(6), 1)]])
p = Press([act("full", 7, delay_start=100, delay_end=100)])
check("delays: nothing at once", (p.feed(True, 0.0), p.feed(True, 0.05)), ([], []))
check("...then down", p.feed(True, 0.1), [(K(7), 1)])
check("...up after its end delay", (p.feed(False, 0.2), p.tick(0.31)), ([], [(K(7), 0)]))
held = set()
p = Press([act("chord", 8, chord_button="l1"), act("full", 9)], lambda b: b in held)
held.add("l1")
check("chorded press: with its chord held, instead of the rest", (p.feed(True, 0.0), p.feed(False, 0.1)),
      ([(K(8), 1)], [(K(8), 0)]))
held.clear()
check("...without it, the regular one", p.feed(True, 0.2), [(K(9), 1)])
p = Press([act("full", 10, toggle=1)])
p.feed(True, 0.0)
check("let go of everything: a toggle too", p.release(0.1), [(K(10), 0)])

# --- the controller through a layout ------------------------------------------------------------
NO_PAD = report.Pad(False, 0, 0, 0)


class Run:
    def __init__(self, layout=layout, overrides=None, speed=1.0):
        self.out, self.moved, self.log, self.t = [], [0, 0], [], 0.0
        self.desk = steamctl_desk.Desk(layout, lambda c, v: self.out.append((c.kind, c.arg, v)), self.move,
                                       self.log.append, speed, overrides)

    def move(self, right, down):
        self.moved[0] += right
        self.moved[1] += down

    def feed(self, *down, lt=0, rt=0, left=NO_PAD, right=NO_PAD, lstick=(0, 0), rstick=(0, 0), dt=0.0075):
        self.t += dt
        self.desk.feed(report.State(0, lt, rt, left, right, report.Stick(*lstick), report.Stick(*rstick)),
                       frozenset(down), self.t)

    def take(self):
        out, self.out = self.out, []
        return out


r = Run()
r.feed("y"), r.feed()
check("a macro: Shift, Alt, L down in order, up the other way", r.take(),
      [("key", 42, 1), ("key", 56, 1), ("key", 38, 1), ("key", 38, 0), ("key", 56, 0), ("key", 42, 0)])
r.feed("l1"), r.feed("l1", "x"), r.feed("l1"), r.feed()
check("a chord: L1 held with X", r.take(), [("key", 44, 1), ("key", 44, 0)])
r.feed("x"), r.feed()
check("...X alone", r.take(), [("key", 45, 1), ("key", 45, 0)])
r.feed("view"), r.feed()
check("a gamepad binding does nothing on the desktop", r.take(), [])
r.feed("b")
for _ in range(90):
    r.feed("b")
check("hold B: Escape, then the Gamepad action set", (r.take(), r.desk.preset, r.log[-1]),
      ([("key", 1, 1), ("key", 1, 0)], 1, "Steam Controller: action set Gamepad"))
r.feed("b"), r.feed(), r.feed("a"), r.feed()
check("...B held through the change does nothing, and A is the gamepad's now", r.take(), [])
for _ in range(90):
    r.feed("l4")
r.feed()
check("...the way back", (r.desk.preset, r.take()), (0, []))
r.feed("r1"), r.feed(), r.feed("r1"), r.feed()
check("a toggled modifier", r.take(), [("key", 29, 1), ("key", 29, 0)])

r = Run()
r.feed("r2", rt=20000), r.feed("r2", rt=32767), r.feed()
check("the right trigger has no group here: nothing", r.take(), [])
r.feed("l2", lt=20000), r.feed("l2", lt=32767), r.feed()
check("the left one: soft pull, then full pull", r.take(),
      [("mouse", "right", 1), ("key", 33, 1), ("mouse", "right", 0), ("key", 33, 0)])

r = Run(overrides={"steam": "steam_menu", "a": "none", "y": "dictate"})
r.feed("steam", "a", "y"), r.feed()
check("Frametop's own buttons, a layout's binding replaced", r.take(),
      [("action", "none", 1), ("action", "steam_menu", 1), ("action", "dictate", 1),
       ("action", "none", 0), ("action", "steam_menu", 0), ("action", "dictate", 0)])

slow = [report.Pad(True, x, 0, 500) for x in range(0, 6000, 20)]
r1, r2 = Run(), Run(speed=0.5)
for pad in slow:
    r1.feed(right=pad), r2.feed(right=pad)
check("the right pad moves the pointer, at the layout's sensitivity times Frametop's trim",
      (r1.moved, r2.moved), ([(r1.moved[0]), 0], [r1.moved[0] // 2, 0]))
check("...twice Frametop's own speed at sensitivity 200 (56 counts there)", 108 <= r1.moved[0] <= 114, True)
r = Run()
r.feed("right_pad", right=report.Pad(True, 0, 0, 20000)), r.feed(right=report.Pad(True, 0, 0, 100))
check("a soft press on the pad clicks", r.take(), [("mouse", "left", 1), ("mouse", "left", 0)])

r = Run()
for k in range(46):  # a full turn clockwise and a bit, from the top
    a = math.radians(90 - k * 8)
    r.feed(left=report.Pad(True, int(20000 * math.cos(a)), int(20000 * math.sin(a)), 500))
check("the left pad's wheel: a turn clockwise is 22 notches down", r.take(), [("wheel", (-1, 0), 1)] * 22)
for k in range(10):
    a = math.radians(90 + k * 8)
    r.feed(left=report.Pad(True, int(20000 * math.cos(a)), int(20000 * math.sin(a)), 500))
check("...and the other way up", r.take(), [("wheel", (1, 0), 1)] * 4)

r = Run()
r.feed("l1"), r.feed("l1", right=report.Pad(True, 2000, 20000, 500)), r.feed("l1", right=report.Pad(True, 20000, 20000, 500))
r.feed("l1"), r.feed()
check("a mode shift: the right pad is a d-pad while L1 is held, diagonals too", (r.take(), r.moved),
      ([("key", 103, 1), ("key", 106, 1), ("key", 103, 0), ("key", 106, 0)], [0, 0]))

r = Run()
for _ in range(100):
    r.feed(rstick=(32767, 0))
r.feed("r3"), r.feed()
check("the right stick as a mouse, and its click", (r.moved[0] > 900, r.moved[1], r.take()),
      (True, 0, [("mouse", "middle", 1), ("mouse", "middle", 0)]))
r.feed(lstick=(30000, 0))
check("a mode Frametop can't play says so once", [line for line in r.log if "radial menu" in line],
      ["Steam Controller: the layout's radial menu on joystick does nothing on the desktop (its click still works)"])

r = Run()
r.feed("r1"), r.feed()
for _ in range(10):
    r.feed("l4", dt=0.03)
r.feed("l4", "r4")
r.take()
r.desk.release(r.t)
check("let go of everything: toggled, turbo and delayed keys come up", r.take(),
      [("key", 29, 0), ("key", 104, 0), ("key", 37, 1), ("key", 37, 0)])

# --- following Steam's file ----------------------------------------------------------------------
with tempfile.TemporaryDirectory() as home:
    folder = os.path.join(home, "73522208", "config", steam_layout.DESKTOP_APP)
    os.makedirs(folder)
    path = os.path.join(folder, "controller_triton.vdf")
    said = []
    watch = steam_layout.Watch(said.append, lambda: steam_layout.find(home))
    got, changed = watch.get(0.0)
    check("no layout saved: Frametop's default", (got.title, changed, said[-1].startswith("Steam Controller: Frametop's")),
          ("Frametop default", True, True))
    with open(path, "w") as f:
        f.write(LAYOUT)
    check("saved: not looked for again at once", watch.get(1.0)[1], False)
    got, changed = watch.get(2.5)
    check("...then Steam's, said with what it skips", (got.revision, changed, said[-1]),
          ("37", True, "Steam Controller: Steam's Desktop Layout, revision 37, 2 action set(s); not on the desktop: 2 gamepad bindings"))
    with open(path, "w") as f:
        f.write('"controller_mappings" {')
    os.utime(path, ns=(1, 1))
    got, changed = watch.get(5.0)
    check("a broken save keeps the last one", (got.revision, changed), ("37", False))

print(f"{len(failures)} failed" if failures else "all passed")
sys.exit(1 if failures else 0)
