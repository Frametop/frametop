#!/usr/bin/env python3
"""ft-floatd's scale for a launched app's window, offline (float_launched): a new app floats at
NEW_APP_SCALE, or at its screen's scale when that is larger; an app that floated before keeps the
scale and size it had. D-Bus and GLib are stand-ins (the dev container has no dbus-python); no
KWin, no ft-screens.

  float/test/launch-scale-test.py
"""
import importlib.util
import os
import sys
import types
from unittest import mock

HERE = os.path.dirname(os.path.realpath(__file__))
glib = types.SimpleNamespace(idle_add=mock.MagicMock(), timeout_add=mock.MagicMock(),
                             timeout_add_seconds=mock.MagicMock(), source_remove=mock.MagicMock(),
                             io_add_watch=mock.MagicMock())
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


d = floatd.Daemon.__new__(floatd.Daemon)  # (no sockets, no KWin)
d.reference = lambda: None
d.in_front = lambda: "in front"
d.primary = lambda: 1
d.screen_mpp = lambda output: 0.001
floated = []
d.float_window = lambda ev, place=None, mpp=None, scale=None: floated.append((ev, place, mpp, scale)) or "f"
launch = types.SimpleNamespace(app="org.kde.kate")


def launched(output_scale, known=None):
    """float_launched for a 1600x1000 window on WL-1, its screen at output_scale; the scale and
    frame it asked float_window for."""
    d.places = {"org.kde.kate": known} if known else {}
    floated.clear()
    ev = {"id": "w1", "output": "WL-1", "frame": {"x": 0, "y": 0, "w": 1600, "h": 1000}}
    with mock.patch.object(floatd, "output_scales", return_value={"WL-1": output_scale}):
        d.float_launched(ev, launch)
    ev, _place, _mpp, scale = floated[0]
    return scale, (ev["frame"]["w"], ev["frame"]["h"])


check("a new app on a 100% screen floats at 150%", launched(1.0), (1.5, (1600, 1000)))
check("a new app on a 150% screen floats at 150%", launched(1.5), (1.5, (1600, 1000)))
check("a new app on a 200% screen keeps its screen's 200%", launched(2.0), (2.0, (1600, 1000)))
check("an app that floated at 125% keeps 125% and its pixels",
      launched(1.0, {"pixels": [2000, 1250], "scale": 1.25}), (1.25, (1600.0, 1000.0)))
check("an app that floated at 125% keeps 125% on a 200% screen too",
      launched(2.0, {"pixels": [2000, 1250], "scale": 1.25}), (1.25, (1600.0, 1000.0)))
check("a saved place without a scale takes the new app's scale for its pixels",
      launched(1.0, {"pixels": [2400, 1500]}), (1.5, (1600.0, 1000.0)))
check("a saved place without pixels is a new app's size and scale",
      launched(1.0, {"mpp": 0.002}), (1.5, (1600, 1000)))

sys.exit(1 if failed else 0)
