"""The Steam Controller's Desktop Layout, as Steam keeps it, read for the Frametop desktop.

Steam keeps one layout for each controller type outside games, its Desktop Layout (Settings >
Controller > Desktop Layout), in Steam Cloud: Steam Controller Configs/<account>/config/413080/
controller_triton.vdf for the 2026 Steam Controller. Steam doesn't act it out on the Frametop
desktop (Frametop holds the controller there, steamctl_link.py), so Frametop does: its bindings,
macros (several keys on one press), long, double, start, release and chorded presses, toggles,
turbo, action sets and mode shifts are read here, and steamctl_desk.py plays them. Bindings for a
game's gamepad (xinput_button, game_action) mean nothing on the desktop and are counted, not kept.

Read only, never written. Pure but for find() and load(). Users: steamctl_desk.py, steamctl.py.
"""
import collections
import glob
import os
from typing import NamedTuple

import steam_keys
import steam_vdf

CONFIGS = "~/.local/share/Steam/steamapps/common/Steam Controller Configs"
DESKTOP_APP = "413080"  # Steam's id for its Desktop Layout
CONTROLLER = "controller_triton"

ACTIVATORS = {"full_press": "full", "soft_press": "soft", "long_press": "long", "double_press": "double",
              "start_press": "start", "release_press": "release", "chorded_press": "chord"}


class Command(NamedTuple):
    """One binding: kind "key" (a key code), "mouse" (a Frametop click action), "wheel" ((up, right)
    notches), "action" (a Frametop action), "preset" (an action set, from 1) or "shift" ((source,
    group id): a mode shift, while held)."""
    kind: str
    arg: object


class Activator(NamedTuple):
    kind: str  # ACTIVATORS' values
    commands: tuple
    settings: dict  # Steam's, as strings ("long_press_time": "600")


class Group(NamedTuple):
    id: str
    mode: str  # Steam's: "absolute_mouse", "dpad", "four_buttons", ...
    inputs: dict  # input name (lowered: "button_a", "click", "dpad_north") -> (Activator, ...)
    settings: dict


class Preset(NamedTuple):
    name: str
    title: str
    sources: dict  # source ("right_trackpad", "switch", ...) -> the group id active there


class Layout(NamedTuple):
    title: str
    revision: str
    groups: dict  # id -> Group
    presets: tuple  # in id order: CHANGE_PRESET n is presets[n - 1]
    skipped: collections.Counter  # what it binds that the desktop can't do, for the log

    def group(self, preset, source, shifts=None):
        """The group a source plays in preset (an index), a mode shift's first. None: nothing."""
        gid = (shifts or {}).get(source) or (self.presets[preset].sources.get(source) if self.presets else None)
        return self.groups.get(gid)


def command(binding, skipped):
    """A "binding" line ("key_press LEFT_SHIFT, Superwhisper, , ") as a Command, or None."""
    words = binding.split(",", 1)[0].split()
    if not words:
        return None
    verb, args = words[0].lower(), words[1:]
    arg = args[0].upper() if args else ""
    if verb == "key_press" and arg in steam_keys.KEYS:
        return Command("key", steam_keys.KEYS[arg])
    if verb == "mouse_button" and arg in steam_keys.MOUSE_BUTTONS:
        return Command("mouse", steam_keys.MOUSE_BUTTONS[arg])
    if verb == "mouse_wheel" and arg in steam_keys.WHEEL:
        return Command("wheel", steam_keys.WHEEL[arg])
    if verb == "controller_action" and arg == "CHANGE_PRESET" and len(args) > 1 and args[1].isdecimal():
        return Command("preset", int(args[1]))
    if verb == "controller_action" and arg in steam_keys.CONTROLLER_ACTIONS:
        return Command("action", steam_keys.CONTROLLER_ACTIONS[arg])
    if verb == "mode_shift" and len(args) > 1:
        return Command("shift", (args[0].lower(), args[1]))
    skipped["gamepad bindings" if verb in ("xinput_button", "game_action") else f"{verb} {arg}".strip()] += 1
    return None


def activators(block, skipped):
    out = []
    for name, act in steam_vdf.blocks(block):
        kind = ACTIVATORS.get(name)
        if kind is None:
            skipped[f"{name} presses"] += 1
            continue
        bindings = steam_vdf.get(act, "bindings")
        found = [command(b, skipped) for b in steam_vdf.every(bindings, "binding")] if isinstance(bindings, list) else []
        settings = steam_vdf.get(act, "settings")
        out.append(Activator(kind, tuple(c for c in found if c),
                             steam_vdf.strings(settings) if isinstance(settings, list) else {}))
    return tuple(out)


def group(block, skipped):
    values = steam_vdf.strings(block)
    inputs = {}
    raw = steam_vdf.get(block, "inputs")
    for name, inp in steam_vdf.blocks(raw) if isinstance(raw, list) else ():
        acts = steam_vdf.get(inp, "activators")
        inputs[name] = activators(acts, skipped) if isinstance(acts, list) else ()
    settings = steam_vdf.get(block, "settings")
    return Group(values.get("id", ""), values.get("mode", ""), inputs,
                 steam_vdf.strings(settings) if isinstance(settings, list) else {})


def parse(text):
    """A layout file's text as a Layout. ValueError if it isn't one."""
    top = steam_vdf.parse(text)
    root = steam_vdf.get(top, "controller_mappings")
    if not isinstance(root, list):
        raise ValueError("not a Steam Input layout")
    skipped = collections.Counter()
    groups = {g.id: g for g in (group(b, skipped) for b in steam_vdf.every(root, "group") if isinstance(b, list))}
    titles = {k: steam_vdf.get(v, "title", k) for k, v in steam_vdf.blocks(steam_vdf.get(root, "actions") or [])}
    presets = []
    for p in steam_vdf.every(root, "preset"):
        if not isinstance(p, list):
            continue
        sources = {}
        for gid, how in steam_vdf.strings(steam_vdf.get(p, "group_source_bindings") or []).items():
            words = how.lower().split()
            if len(words) >= 2 and words[1] == "active" and "modeshift" not in words[2:]:
                sources[words[0]] = gid
        pid = steam_vdf.get(p, "id", "0")
        name = steam_vdf.get(p, "name", "")
        presets.append((int(pid) if pid.isdecimal() else len(presets), Preset(name, titles.get(name.lower(), name), sources)))
    if not presets:
        raise ValueError("a layout with no action set")
    values = steam_vdf.strings(root)
    return Layout(values.get("title", ""), values.get("revision", ""), groups,
                  tuple(p for _, p in sorted(presets, key=lambda p: p[0])), skipped)


def find(configs=CONFIGS, controller=CONTROLLER):
    """The newest saved Desktop Layout for the controller among the accounts on this machine, or None."""
    paths = glob.glob(os.path.join(glob.escape(os.path.expanduser(configs)), "*", "config", DESKTOP_APP,
                                   f"{controller}.vdf"))
    stamped = []
    for path in paths:
        try:
            stamped.append((os.stat(path).st_mtime, path))
        except OSError:
            pass
    return max(stamped)[1] if stamped else None


def load(path):
    """The layout in path. OSError or ValueError if it can't be read as one."""
    with open(path, encoding="utf-8", errors="replace") as f:
        return parse(f.read())


class Watch:
    """The layout to play: Steam's newest Desktop Layout for the controller, read again whenever
    Steam saves it (looked for every CHECK_S), else BUILT_IN. One that can't be read keeps the last."""
    CHECK_S = 2.0

    def __init__(self, log, find=find, load=load):
        self.log, self.find, self.load = log, find, load
        self.layout = parse(BUILT_IN)
        self.stamp, self.checked = (), None  # (): not looked yet

    def get(self, now):
        """(the layout, whether it changed since the last call that said so)."""
        if self.checked is not None and now - self.checked < self.CHECK_S:
            return self.layout, False
        self.checked = now
        path = self.find()
        try:
            stamp = (path, os.stat(path).st_mtime_ns) if path else None
        except OSError:
            stamp = None
        if stamp == self.stamp:
            return self.layout, False
        self.stamp = stamp
        if stamp is None:
            self.layout = parse(BUILT_IN)
            self.log("Steam Controller: Frametop's default layout (Steam has no Desktop Layout for it here)")
            return self.layout, True
        try:
            self.layout = self.load(path)
        except (OSError, ValueError) as e:
            self.log(f"Steam Controller: Steam's Desktop Layout can't be read ({e}); the last one stays")
            return self.layout, False
        skipped = ", ".join(f"{n} {what}" for what, n in sorted(self.layout.skipped.items()))
        self.log(f"Steam Controller: Steam's Desktop Layout, revision {self.layout.revision or '?'}, "
                 f"{len(self.layout.presets)} action set(s)" + (f"; not on the desktop: {skipped}" if skipped else ""))
        return self.layout, True


# Frametop's own, for a controller Steam has no Desktop Layout for on this machine: close to Steam's
# default. The right pad is the mouse and the left one scrolls (swiping up and down), the right
# trigger clicks and the left one right-clicks, A is Enter, B Escape, X the keyboard and the d-pad
# the arrow keys.
BUILT_IN = """
"controller_mappings"
{
  "title" "Frametop default"
  "group" { "id" "0" "mode" "four_buttons" "inputs" {
    "button_a" { "activators" { "Full_Press" { "bindings" { "binding" "key_press RETURN" } } } }
    "button_b" { "activators" { "Full_Press" { "bindings" { "binding" "key_press ESCAPE" } } } }
    "button_x" { "activators" { "Full_Press" { "bindings" { "binding" "controller_action SHOW_KEYBOARD" } } } } } }
  "group" { "id" "1" "mode" "dpad" "inputs" {
    "dpad_north" { "activators" { "Full_Press" { "bindings" { "binding" "key_press UP_ARROW" } } } }
    "dpad_south" { "activators" { "Full_Press" { "bindings" { "binding" "key_press DOWN_ARROW" } } } }
    "dpad_east" { "activators" { "Full_Press" { "bindings" { "binding" "key_press RIGHT_ARROW" } } } }
    "dpad_west" { "activators" { "Full_Press" { "bindings" { "binding" "key_press LEFT_ARROW" } } } } } }
  "group" { "id" "2" "mode" "absolute_mouse" "inputs" {
    "click" { "activators" { "Full_Press" { "bindings" { "binding" "mouse_button LEFT" } } } } } }
  "group" { "id" "3" "mode" "scrollwheel" "inputs" {
    "scroll_clockwise" { "activators" { "Full_Press" { "bindings" { "binding" "mouse_wheel SCROLL_DOWN" } } } }
    "scroll_counterclockwise" { "activators" { "Full_Press" { "bindings" { "binding" "mouse_wheel SCROLL_UP" } } } }
    "click" { "activators" { "Full_Press" { "bindings" { "binding" "mouse_button MIDDLE" } } } } }
    "settings" { "scroll_type" "2" } }
  "group" { "id" "4" "mode" "trigger" "inputs" {
    "edge" { "activators" { "Full_Press" { "bindings" { "binding" "mouse_button RIGHT" } } } } } }
  "group" { "id" "5" "mode" "trigger" "inputs" {
    "edge" { "activators" { "Full_Press" { "bindings" { "binding" "mouse_button LEFT" } } } } } }
  "preset" { "id" "0" "name" "Default" "group_source_bindings" {
    "0" "button_diamond active" "1" "dpad active" "2" "right_trackpad active" "3" "left_trackpad active"
    "4" "left_trigger active" "5" "right_trigger active" } }
}
"""
