#!/usr/bin/env python3
"""ft-floatd's password prompts, offline: pkexec's polkit dialog (or an SSH or GPG passphrase) opened from a
floating window shows as a dialog over that window's panel ("sub"), moved onto its output first when KWin put
it elsewhere, and isn't floated on its own; with no floating window it's left to the screens. D-Bus and GLib
are stand-ins; KWin's outputs are made up.

  float/test/prompt-test.py
"""
import importlib.util
import os
import sys
import types
from unittest import mock

HERE = os.path.dirname(os.path.realpath(__file__))
glib = types.SimpleNamespace(idle_add=mock.MagicMock(), timeout_add=mock.MagicMock(), timeout_add_seconds=mock.MagicMock(),
                             source_remove=mock.MagicMock(), io_add_watch=mock.MagicMock())
repository = types.SimpleNamespace(GLib=glib, Gio=mock.MagicMock())
for name, module in {"dbus": mock.MagicMock(), "dbus.mainloop": mock.MagicMock(),
                     "dbus.mainloop.glib": mock.MagicMock(), "dbus.service": mock.MagicMock(),
                     "gi": types.SimpleNamespace(repository=repository), "gi.repository": repository}.items():
    sys.modules[name] = module
sys.path.insert(0, os.path.dirname(HERE))  # (ft_apps, next to it)
spec = importlib.util.spec_from_file_location("ft_floatd", os.path.join(HERE, "..", "ft_floatd.py"))
floatd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(floatd)

failed = 0


def check(what, got, want):
    global failed
    ok = got == want
    failed += not ok
    print(f"{'ok  ' if ok else 'FAIL'}  {what}" + ("" if ok else f": got {got!r}, want {want!r}"))


# WL-0 the screen; WL-1 and WL-2 spares, Frametop Settings floating on WL-1 at scale 2.
RECTS = {"WL-0": (0, 0, 2560, 1440), "WL-1": (4000, 0, 1200, 900), "WL-2": (6000, 0, 1000, 800)}
floatd.output_rects = lambda: RECTS
floatd.output_scales = lambda: {"WL-0": 1.0, "WL-1": 2.0, "WL-2": 1.0}


def daemon():
    d = floatd.Daemon.__new__(floatd.Daemon)  # (no sockets, no KWin)
    d.screens_n, d.gone, d.windows, d.launches, d.tear = 1, set(), {}, [], None
    d.sub_numbers, d.next_sub = {}, 1
    d.prompt = floatd.ft_floatprompt.Prompts(d, floatd.log)
    d.app_keys = mock.MagicMock()  # (what the relay hears: appkeys-test.py)
    d.slots = [types.SimpleNamespace(index=2, output="WL-1", window=None), types.SimpleNamespace(index=3, output="WL-2", window=None)]
    d.asked, d.commands, d.floated = [], [], []
    d.screens = types.SimpleNamespace(ask=lambda text, quiet=False: d.asked.append(text) or "ok")
    d.command = lambda **c: d.commands.append(c)
    d.float_window = lambda ev, **k: d.floated.append(ev["id"])
    d.float_launched = lambda ev, launch: d.floated.append(ev["id"])
    d.concealed = lambda: {1}   # (the screen hidden: anything else would float)
    d.floats = {}
    return d


def window(wid, output, cls, x=4300, y=300, w=600, h=250):
    x0, y0, w0, h0 = RECTS[output]
    return {"id": wid, "pid": 7, "cls": cls, "app": "org.kde." + cls, "output": output, "normal": True, "popup": False,
            "transient": False, "parent": "", "frame": {"x": x, "y": y, "w": w, "h": h},
            "outputRect": {"x": x0, "y": y0, "w": w0, "h": h0}}


d = daemon()
settings = floatd.Float("set", d.slots[0], {"output": "WL-0"})
settings.scale = 2.0
d.floats = {"set": settings}
d.slots[0].window = settings
d.on_event({"ev": "activated", "id": "set"})
check("the floating window made active is remembered", d.prompt.last_active, "set")

# KWin opens it on Settings' output: a dialog over Settings' panel, at its place in pixels
d.on_event(dict(window("pk", "WL-1", "polkit-kde-authentication-agent-1"), ev="added"))
check("not floated on its own", d.floated, [])
check("over Settings' panel, at scale 2", d.asked[-1], "sub 2 1 600 600 1200 500")
d.on_event(dict(window("pk", "WL-1", "polkit-kde-authentication-agent-1", x=4310), ev="geometry"))
check("it moves: the dialog follows", d.asked[-1], "sub 2 1 620 600 1200 500")
d.on_event({"ev": "removed", "id": "pk"})
check("closed: the dialog goes", (d.asked[-1], d.prompt.owners), ("sub 2 1 off", {}))

# KWin opens it on the hidden screen: moved, centred, onto Settings' output first, then shown there
d.on_event(dict(window("pk2", "WL-0", "polkit-kde-authentication-agent-1", x=100, y=100), ev="added"))
check("not floated from the hidden screen", d.floated, [])
check("moved onto Settings' output, centred", d.commands[-1],
      {"cmd": "place", "id": "pk2", "output": "WL-1", "x": 4300, "y": 325, "w": 600, "h": 250})
d.on_event(dict(window("pk2", "WL-1", "polkit-kde-authentication-agent-1", x=4300, y=325), ev="output"))
check("...then over its panel", d.asked[-1], "sub 2 2 600 650 1200 500")

# an SSH passphrase by its app name, the same
d.on_event(dict(window("ssh", "WL-1", "x", x=4000, y=0) | {"cls": "ksshaskpass", "app": "org.kde.ksshaskpass"}, ev="added"))
check("an SSH passphrase too", d.asked[-1], "sub 2 3 0 0 1200 500")

# no floating window: left alone (the screens' rules place it); any other new window: as before
d2 = daemon()
check("no floating window: not taken", d2.prompt.place(dict(window("pk", "WL-0", "polkit-kde-authentication-agent-1"), ev="added"), floatd.output_rects), False)
check("another app's window isn't a prompt", d.prompt.place(dict(window("app", "WL-1", "dolphin"), ev="added"), floatd.output_rects), False)
check("nor a transient dialog", floatd.ft_floatprompt.is_prompt(dict(window("t", "WL-1", "dolphin"), transient=True)), False)

# a window on the screens made active since: the prompt is in front of you there already (Fable, 2026-12-07)
d3 = daemon()
d3.floats = {"set": settings}
d3.on_event({"ev": "activated", "id": "set"})
d3.on_event(dict(window("kate", "WL-0", "kate"), ev="activated"))
check("a screen window active: left to the screens", d3.prompt.place(dict(window("pk", "WL-0", "polkit-kde-authentication-agent-1"), ev="added"), floatd.output_rects), False)
d3.on_event({"ev": "activated", "id": "set"})
d3.on_event(dict(window("dlg", "WL-1", "dolphin"), transient=True, ev="activated"))
d3.on_event(dict(window("menu", "WL-1", "dolphin"), popup=True, ev="activated"))
check("its dialogs and popups don't count", d3.prompt.last_active, "set")
# centred on the spare as KWin has it (kscreen-doctor's scale 1 for a spare makes its rect its size in pixels)
d3.windows["set"] = dict(window("set", "WL-1", "settings"), outputRect={"x": 4000, "y": 0, "w": 600, "h": 450})
d3.on_event(dict(window("pk4", "WL-0", "polkit-kde-authentication-agent-1", x=100, y=100), ev="added"))
check("centred in KWin's rect for the spare", (d3.commands[-1]["x"], d3.commands[-1]["y"]), (4000, 100))

# a window made active on the screens, then floated: KWin says nothing again, and it's still the active one (Fable, 2026-12-07)
d4 = daemon()
d4.on_event(dict(window("kate", "WL-0", "kate"), ev="activated"))
kate = floatd.Float("kate", d4.slots[0], {"output": "WL-0"})
kate.scale = 2.0
d4.floats = {"kate": kate}
d4.slots[0].window = kate
check("floated after it was made active: its prompt goes over it", d4.prompt.owner(), kate)

# nothing activated since ft-floatd started: the app window KWin made active last, floating or not (Neon, 2026-12-07)
d5 = daemon()
d5.floats = {"set": settings}
d5.windows = {"set": dict(window("set", "WL-1", "settings"), activeAt=5),
              "kate": dict(window("kate", "WL-0", "kate"), activeAt=9),
              "menu": dict(window("menu", "WL-0", "kate"), popup=True, activeAt=12)}
check("started with a screen window active last: no owner", d5.prompt.owner(), None)
d5.windows["set"]["activeAt"] = 10
check("...with the floating one active last: that one", d5.prompt.owner(), settings)
d6 = daemon()
d6.floats = {"set": settings}
d6.windows = {"set": window("set", "WL-1", "settings"), "kate": window("kate", "WL-0", "kate")}
check("none known active (a dialog was): no owner", d6.prompt.owner(), None)
# KWin's rect for the window's output only while it's on its spare (Neon, 2026-12-07)
d5.windows["set"] = dict(window("set", "WL-0", "settings"), outputRect={"x": 0, "y": 0, "w": 2560, "h": 1440})
check("its last report from elsewhere: the spare's rect from kscreen", d5.prompt.rect(settings, floatd.output_rects), RECTS["WL-1"])

sys.exit(1 if failed else 0)
