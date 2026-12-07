#!/usr/bin/env python3
"""ft-floatd keeps a floating window fitted to its spare (ft_floatfit.py, docs/floating-windows.md,
"Staying fitted"): a window KWin moves off its spare goes back on it, and only dock docks it;
a window taken over floats at the scale KWin reports, not kscreen-doctor's 1; a spare is sized again
at the new scale even when ft-floatd thinks it had that scale; and a spare whose size or scale isn't
as asked is asked again, a few times. D-Bus and GLib are stand-ins; KWin and ft-screens are fakes.

  float/test/fit-test.py
"""
import importlib.util
import os
import sys
import types
from unittest import mock

HERE = os.path.dirname(os.path.realpath(__file__))
timers = {}


def timeout_add(ms, fn):
    timers[len(timers) + 1000] = fn
    return len(timers) + 999


glib = types.SimpleNamespace(idle_add=mock.MagicMock(), timeout_add=timeout_add, timeout_add_seconds=mock.MagicMock(),
                             source_remove=lambda n: timers.pop(n, None), io_add_watch=mock.MagicMock())
repository = types.SimpleNamespace(GLib=glib, Gio=mock.MagicMock())
for name, module in {"dbus": mock.MagicMock(), "dbus.mainloop": mock.MagicMock(),
                     "dbus.mainloop.glib": mock.MagicMock(), "dbus.service": mock.MagicMock(),
                     "gi": types.SimpleNamespace(repository=repository), "gi.repository": repository}.items():
    sys.modules[name] = module
sys.path.insert(0, os.path.dirname(HERE))
spec = importlib.util.spec_from_file_location("ft_floatd", os.path.join(HERE, "..", "ft_floatd.py"))
floatd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(floatd)
fit = floatd.ft_floatfit

failed = 0


def check(what, got, want):
    global failed
    ok = got == want
    failed += not ok
    print(f"{'ok  ' if ok else 'FAIL'}  {what}" + ("" if ok else f": got {got!r}, want {want!r}"))


# ---- the rules
check("as asked: fits", fit.misfit((2306, 1570), (2306, 1570), 1.55, 1.55), [])
check("not known yet: fits", fit.misfit((2306, 1570), None, 1.55, None), [])
check("the size off", fit.misfit((1700, 1226), (3313, 2389), 1.0, 1.0), ["size"])
check("the scale off", fit.misfit((1700, 1226), (1700, 1226), 1.55, 1.0), ["scale"])
check("three back in a minute, then no more", [fit.may_restore([0, 10, 20][:n], 30) for n in range(4)],
      [True, True, True, False])
check("...and again after a minute", fit.may_restore([0, 10, 20], 75), True)
check("put at 1703x969, KWin made it 1116x744: off", fit.resized_early((1703, 969), (1116, 744), 5, 1, 2), True)
check("...within a logical pixel: not", fit.resized_early((1703, 969), (1704, 968), 5, 1, 2), False)
check("...after PLACED_SECONDS: the user's", fit.resized_early((1703, 969), (1116, 744), 5, 6, 2), False)

# ---- the daemon, faked
asks, commands, kscreens = [], [], []
toplevel = {}


def ask(text, quiet=False):
    asks.append(text)
    if text == "toplevels":
        return "ok %d\n" % len(toplevel) + "".join(f"{i} {w}x{h} 5 x\n" for i, (w, h) in toplevel.items())
    if text == "screens":
        return "ok 1 1:2150x1080:1.659"
    if text.startswith("get "):
        return "ok 0 1 -2 1 0 0 0 1 0 0 0 1 1 1 0 none"
    return "ok"


d = floatd.Daemon.__new__(floatd.Daemon)
d.screens = types.SimpleNamespace(ask=ask)
d.margin, d.places, d.screens_n, d.pending, d.waiter = 300, {}, 1, [], None
d.windows, d.gone, d.launches, d.sub_numbers, d.tear = {}, set(), [], {}, None
d.prompt = floatd.ft_floatprompt.Prompts(d, floatd.log)
d.fit = fit.Fitter(d, floatd.log, lambda *a: floatd.kscreen(*a), floatd.whole, timeout_add, glib.source_remove)
d.primary = lambda: 0
d.reference = lambda: None
d.command = lambda **cmd: commands.append(cmd)
floatd.kscreen = lambda *a: kscreens.append(a) or ""
floatd.output_scales = lambda: {"WL-0": 1.0}
floatd.save_places = lambda places: None
d.slots = [floatd.Slot(k, 1) for k in range(8)]
d.floats = {}


def window(wid, output, x, y, w, h, scale=1.0, ev="geometry"):
    o = {"WL-0": (0, 0, 2150, 1080)}.get(output) or next((s.pos + (w + 600, h + 600)) for s in d.slots if s.output == output)
    return {"ev": ev, "id": wid, "output": output, "outputScale": scale, "normal": True, "cls": "org.kde.konsole",
            "app": "org.kde.konsole", "outputRect": {"x": o[0], "y": o[1], "w": o[2], "h": o[3]},
            "frame": {"x": x, "y": y, "w": w, "h": h}, "client": {"x": x, "y": y + 30, "w": w, "h": h - 30}}


# Taken over as ft-floatd starts: at KWin's scale, 1.55 (kscreen-doctor would say 1).
slot = d.slots[0]
x0, y0 = slot.pos[0] + 300 / 1.55, slot.pos[1] + 300 / 1.55
d.seen(window("k", "WL-1", x0, y0, 1099, 625, scale=1.55, ev="added"))
f = d.floats.get("k")
check("taken over", f is not None and f.slot is slot, True)
check("...at the scale KWin reports", (f.scale, slot.kscale), (1.55, 1.55))

# KWin moves the window to the screen on its own (the session's start turned the spares off and on): back on the spare.
commands.clear()
d.follow(f, window("k", "WL-0", 100, 100, 1099, 625))
check("a geometry event off its spare changes nothing", (f.frame["x"], commands), (x0, []))
d.seen(window("k", "WL-0", 100, 100, 1099, 625, ev="output"))
check("not docked: still floating", d.floats.get("k") is f and slot.window is f, True)
check("...the spare on again at its scale", any(f"output.{slot.output}.enable" in a and f"output.{slot.output}.scale.1.55" in a
                                                for a in kscreens), True)
check("...and the window back on it", commands[-1]["cmd"] == "place" and commands[-1]["output"] == slot.output, True)
check("...at its size in pixels", (round(commands[-1]["w"] * 1.55), round(commands[-1]["h"] * 1.55)), (1703, 969))
for _ in range(2):
    d.seen(window("k", "WL-0", 100, 100, 1099, 625, ev="output"))
d.seen(window("k", "WL-0", 100, 100, 1099, 625, ev="output"))
check("a fourth time in a minute: it stays docked", "k" in d.floats, False)

# Docked (dock sent it): docked.
d.seen(window("k2", "WL-1", x0, y0, 1099, 625, scale=1.55, ev="added"))
f2 = d.floats["k2"]
d.concealed = lambda: set()
d.dock(f2)
d.seen(window("k2", "WL-0", 100, 100, 1099, 625, ev="output"))
check("docked: not floating", "k2" in d.floats, False)

# Floated at scale 1 onto a spare ft-floatd thinks is at 1 (it was at 1.95 before it started): its size is asked
# again once it's on at 1, so KWin doesn't keep the old scale's (Konsole on WL-2 at 3313x2389, 2026-12-07).
slot2 = d.free_slot()
slot2.kscale = 1.0
asks.clear()
d.float_window(window("k3", "WL-0", 100, 100, 1099, 625, ev="float-request"), place=([0, 1, -2], [1, 0, 0], [0, 1, 0], [0, 0, 1]))
sizes = [a for a in asks if a.startswith(f"size {slot2.index} ")]
check("the spare's size asked again after it's on", len(sizes), 2)
check("...in scale 1's terms", sizes[-1], f"size {slot2.index} 1699 1225")

# The fit check: the size KWin has isn't the one asked: asked again, three times, then logged.
f3 = d.floats["k3"]
f3.kwin_scale = 1.0
toplevel[slot2.index] = (3313, 2389)
asks.clear()
for _ in range(5):
    d.fit.check(f3)
check("size off: asked again three times, then left", len([a for a in asks if a.startswith(f"size {slot2.index} ")]), 3)
toplevel[slot2.index] = slot2.size
d.fit.check(f3)
check("fits: the count starts over", f3.fixes, 0)
f3.kwin_scale = 1.95
kscreens.clear()
d.fit.check(f3)
check("scale off: KWin told the window's", kscreens[-1], (f"output.{slot2.output}.scale.1",))

# Put on its spare at 1703x969, KWin fits it to the spare before the spare's size took: put back to its size.
toplevel.clear()
slot3 = d.free_slot()
d.float_window(window("k4", "WL-0", 100, 100, 1099, 625, ev="float-request", scale=1.55), scale=1.55,
               place=([0, 1, -2], [1, 0, 0], [0, 1, 0], [0, 0, 1]))
f4 = d.floats["k4"]
check("put on at its size", f4.placed, (1703, 969))
toplevel[slot3.index] = slot3.size
commands.clear()
xs, ys = slot3.pos[0] + 300 / 1.55, slot3.pos[1] + 300 / 1.55
d.follow(f4, window("k4", slot3.output, xs, ys, 720, 480, scale=1.55))
d.fit.check(f4)
check("720x480 logical: its size again", [(c["cmd"], round(c["w"] * 1.55), round(c["h"] * 1.55)) for c in commands if c["id"] == "k4"][-1:],
      [("geometry", 1703, 969)])
# KWin shrinks it as it turns the spare off, then moves it off: back at the size it was put at.
d.follow(f4, window("k4", slot3.output, xs, ys, 720, 480, scale=1.55))
d.seen(window("k4", "WL-0", 100, 100, 720, 480, ev="output", scale=1.0))
check("restored at the size it was put at", (round(commands[-1]["w"] * 1.55), round(commands[-1]["h"] * 1.55)), (1703, 969))
d.request(f"resize {slot3.index} 1200 800")
check("a resize of the user's: no longer put back", f4.placed, None)

# KWin fits it to the spare before the spare took its size: the spare isn't shrunk to it, nor that size kept
# (Neon, 2026-12-07: the window was put back at 1703x969 into a spare sized for the early one).
toplevel.clear()
kept = []
d.keep_soon = lambda f: kept.append(f.id)
slot5 = d.free_slot()
d.float_window(window("k5", "WL-0", 100, 100, 1099, 625, ev="float-request", scale=1.55), scale=1.55,
               place=([0, 1, -2], [1, 0, 0], [0, 1, 0], [0, 0, 1]))
f5, want5 = d.floats["k5"], slot5.want
x5, y5 = slot5.pos[0] + 300 / 1.55, slot5.pos[1] + 300 / 1.55
d.follow(f5, window("k5", slot5.output, x5, y5, 1099, 600, scale=1.55))
check("an early size: the spare keeps its size", slot5.want, want5)
check("...and the size isn't kept", kept, [])
toplevel[slot5.index] = slot5.size
commands.clear()
d.fit.check(f5)
check("...the window put back at its size", [(c["cmd"], round(c["w"] * 1.55), round(c["h"] * 1.55)) for c in commands], [("geometry", 1703, 969)])
for _ in range(3):
    d.fit.check(f5)
check("it stays at that size: the app's after three tries", f5.placed, None)
check("...and the spare follows it", slot5.want, (1703 + 600, 930 + 600))

# dock sent it, but it never left: KWin moving it later isn't docking.
d.seen(window("k6", d.free_slot().output, 0, 0, 1099, 625, scale=1.55, ev="added"))
f6 = d.floats["k6"]
d.fit.docked(f6)
f6.docking_until -= fit.DOCK_SECONDS + 1
d.seen(window("k6", "WL-0", 100, 100, 1099, 625, ev="output"))
check("a dock long ago: put back on its spare", d.floats.get("k6") is f6, True)

# An early fit that fills the spare isn't it going full screen (Fable, 2026-12-07).
toplevel.clear()
slot7 = d.free_slot()
d.float_window(window("k7", "WL-0", 100, 100, 1099, 625, ev="float-request", scale=1.55), scale=1.55,
               place=([0, 1, -2], [1, 0, 0], [0, 1, 0], [0, 0, 1]))
f7, want7 = d.floats["k7"], slot7.want
ev7 = window("k7", slot7.output, slot7.pos[0], slot7.pos[1], 720, 480, scale=1.55)
ev7["outputRect"] = dict(ev7["frame"])
d.follow(f7, ev7)
check("fills the spare early: not full screen", (f7.full, slot7.want), (False, want7))

# Both its size and its window off: the spare's size taken before the window's put back (Neon, 2026-12-07).
toplevel[slot7.index] = (100, 100)
order = []
real_sized, real_command = d.sized, d.command
d.sized = lambda slot, size, timeout=1.0: order.append("sized") or True
d.command = lambda **cmd: order.append(cmd["cmd"])
d.fit.check(f7)
check("...sized, then the window put back", [o for o in order if o in ("sized", "geometry")][-2:], ["sized", "geometry"])
# PLACED_SECONDS pass before it's fitted: its size is the app's, and the spare follows it (Neon, 2026-12-07).
d.sized, d.command = real_sized, real_command
f7.placed_until, f7.fixes = 0, 0
f7.last = window("k7", slot7.output, slot7.pos[0] + 300 / 1.55, slot7.pos[1] + 300 / 1.55, 720, 480, scale=1.55)
d.fit.check(f7)
check("placed long ago: its size is the app's", f7.placed, None)
check("...and the spare follows it", slot7.want, (1116 + 600, 744 + 600))

# Its last report KWin's early fit filling the spare, PLACED_SECONDS passed: the app's size, not full screen (Neon, pass 3).
toplevel.clear()
slot8 = d.free_slot()
d.float_window(window("k8", "WL-0", 100, 100, 1099, 625, ev="float-request", scale=1.55), scale=1.55,
               place=([0, 1, -2], [1, 0, 0], [0, 1, 0], [0, 0, 1]))
f8 = d.floats["k8"]
ev8 = window("k8", slot8.output, slot8.pos[0], slot8.pos[1], 720, 480, scale=1.55)
ev8["outputRect"] = dict(ev8["frame"])
d.follow(f8, ev8)
f8.placed_until = 0
d.fit.check(f8)
check("a stale early fill, accepted: not full screen", (f8.placed, f8.full), (None, False))

# At the size it was put at, PLACED_SECONDS passed: that size stays the one to restore (Fable, pass 3).
toplevel.clear()
slot9 = d.free_slot()
d.float_window(window("k9", "WL-0", 100, 100, 1099, 625, ev="float-request", scale=1.55), scale=1.55,
               place=([0, 1, -2], [1, 0, 0], [0, 1, 0], [0, 0, 1]))
f9 = d.floats["k9"]
toplevel[slot9.index] = slot9.size
x9, y9 = slot9.pos[0] + 300 / 1.55, slot9.pos[1] + 300 / 1.55
d.follow(f9, window("k9", slot9.output, x9, y9, 1099, 625, scale=1.55))
f9.placed_until = 0
d.fit.check(f9)
check("as put, long ago: still the size to restore", f9.placed, (1703, 969))
d.follow(f9, window("k9", slot9.output, x9, y9, 720, 480, scale=1.55))
d.seen(window("k9", "WL-0", 100, 100, 720, 480, ev="output", scale=1.0))
check("...KWin shrinks it and moves it off: back at that size", (round(commands[-1]["w"] * 1.55), round(commands[-1]["h"] * 1.55)), (1703, 969))

# PLACED_SECONDS passed with no report from it yet: its spare is still checked (Neon, pass 3).
toplevel.clear()
slot10 = d.free_slot()
d.float_window(window("k10", "WL-0", 100, 100, 1099, 625, ev="float-request", scale=1.55), scale=1.55,
               place=([0, 1, -2], [1, 0, 0], [0, 1, 0], [0, 0, 1]))
f10 = d.floats["k10"]
toplevel[slot10.index] = (100, 100)
f10.placed_until, f10.fixes = 0, 0
asks.clear()
d.fit.check(f10)
check("no report yet: the spare's size asked again", any(a.startswith(f"size {slot10.index} ") for a in asks), True)

# The app won't take its placed size: once that's accepted, the spare's new size gets its own tries (pass 4).
f10.fixes, f10.placed, f10.placed_until = fit.MAX_FIXES, (1703, 969), 0
f10.last = window("k10", slot10.output, slot10.pos[0] + 300 / 1.55, slot10.pos[1] + 300 / 1.55, 720, 480, scale=1.55)
f10.frame = f10.last["frame"]
d.fit.check(f10)
check("accepted: its repair count starts over", f10.fixes, 0)

sys.exit(1 if failed else 0)
