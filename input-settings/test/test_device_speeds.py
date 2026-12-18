"""Frametop Settings' Speed per device (device_speeds.py, DeviceSpeeds.qml on the Pointer page) and the
rules it saves (conf/ft_device_speed.py), offline: a speed is clamped to its range and kept off the
rules at 1, a bad one is ignored, the rows are the connected mice and the saved ones away, a slider's
moves are saved in one edit once it rests, and the page loads with a row per mouse and no QML
warnings. HOME is a temporary directory; nothing goes to a relay. Needs PySide6 (the page's test:
Kirigami too; the image's python3).
Run: python3 input-settings/test/test_device_speeds.py"""
import os
import sys
import tempfile
import time
import unittest
from pathlib import Path

os.environ["HOME"] = tempfile.mkdtemp()
os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "input-settings"))
sys.path.insert(0, str(ROOT / "settings"))
import ft_input_settings as fis  # noqa: E402  (puts conf/ on the path)
import device_speeds as ds  # noqa: E402
import ft_device_speed as fds  # noqa: E402
import ft_settings  # noqa: E402  (Frametop Settings, the window the page is in)
from PySide6.QtCore import Q_ARG, Q_RETURN_ARG, QMetaObject, QObject  # noqa: E402
from PySide6.QtQuick import QQuickItem  # noqa: E402
from PySide6.QtGui import QGuiApplication  # noqa: E402
from PySide6.QtQml import QQmlApplicationEngine  # noqa: E402

PAD = "d9:32:10:db:4b:c0"
MOUSE = "usb:046d:c52b:Logitech USB Receiver"


def device(device_id, name, kinds=("mouse",), role="pointer", connected=True):
    return {"id": device_id, "name": name, "kinds": list(kinds), "role": role, "connected": connected}


def spin(seconds):
    app = QGuiApplication.instance() or QGuiApplication([])
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        app.processEvents()
        time.sleep(0.01)


class Rules(unittest.TestCase):
    def test_speeds_read_clamped_and_lowercased(self):
        rules = {"devices": {PAD.upper(): {"speed": 9}, MOUSE: {"speed": 0.73, "role": "pointer"},
                             "a": {"speed": "fast"}, "b": {"speed": True}, "c": {"speed": 1.0}, "d": "junk"}}
        self.assertEqual(fds.speeds(rules), {PAD: fds.MAX, MOUSE.lower(): 0.75})
        self.assertEqual(fds.of(fds.speeds(rules), "e"), fds.DEFAULT)
        self.assertEqual(fds.speeds({"devices": []}), {})

    def test_put_keeps_the_role_and_takes_the_default_away(self):
        rules = {"devices": {MOUSE: {"role": "pointer", "name": "Receiver"}}}
        fds.put(rules, MOUSE, "Other name", 1.5)
        self.assertEqual(rules["devices"][MOUSE], {"role": "pointer", "name": "Receiver", "speed": 1.5})
        fds.put(rules, MOUSE, "", fds.DEFAULT)
        self.assertEqual(rules["devices"][MOUSE], {"role": "pointer", "name": "Receiver"})
        fds.put(rules, PAD, "Steam Ctrl (BT)", 0.5)
        fds.put(rules, PAD, "", 1.0)
        self.assertNotIn(PAD, rules["devices"])  # nothing else saved for it: no entry left


class Rows(unittest.TestCase):
    def test_connected_mice_and_saved_ones_away(self):
        devices = [device(MOUSE, "Receiver"), device(PAD, "Steam Ctrl (BT)", ("mouse", "keyboard"), "combo"),
                   device("kb", "Keyboard", ("keyboard",), "passthrough"),
                   device("away", "Away mouse", (), connected=False), device("gone", "Gone", (), connected=False)]
        rules = {"devices": {"away": {"speed": 2.0}, "kb": {"speed": 3.0}}}
        self.assertEqual([(r["id"], r["speed"], r["connected"]) for r in ds.rows(devices, rules)],
                         [(MOUSE, 1.0, True), (PAD, 1.0, True), ("away", 2.0, False)])
        self.assertEqual(ds.rows(devices, rules, {PAD: 0.5})[1]["speed"], 0.5)


class Saving(unittest.TestCase):
    def test_moves_save_once_in_one_edit(self):
        QGuiApplication.instance() or QGuiApplication([])
        rules, edits = {"devices": {}}, []

        def edit(change):
            edits.append(1)
            change(rules)
        speeds = ds.DeviceSpeeds(lambda: [device(MOUSE, "Receiver")], lambda: rules, edit)
        for v in (1.1, 1.2, 1.35):
            speeds.setSpeed(MOUSE, "Receiver", v)
        self.assertEqual(speeds.rows[0]["speed"], 1.35)  # shown before it's saved
        self.assertEqual(edits, [])
        spin(ds.DeviceSpeeds.SAVE_MS / 1000 + 0.2)
        self.assertEqual((len(edits), rules["devices"][MOUSE]["speed"]), (1, 1.35))


class Page(unittest.TestCase):
    def test_pointer_page_has_a_row_per_mouse(self):
        app = QGuiApplication.instance() or QGuiApplication([])
        b = fis.Backend()
        b._send = lambda text, to=fis.RELAY: True
        b._relay_ok = False
        b.notifier.setEnabled(False)
        b._nodes = [{"id": MOUSE, "name": "Receiver", "bus": "usb", "kinds": ["mouse"], "path": "/dev/input/a",
                     "role": "pointer", "grabbed": True, "uinput": False}]
        errors = []
        engine = QQmlApplicationEngine()
        engine.warnings.connect(lambda ws: errors.extend(w.toString() for w in ws))
        ft_settings.load(engine, ft_settings.Settings(start="pointer", backends={"input": b}))
        if not engine.rootObjects():
            self.skipTest("Frametop Settings didn't load here (no Kirigami?): " + "; ".join(errors[:3]))
        window = engine.rootObjects()[0]
        window.setProperty("visible", True)
        b.devicesChanged.emit()
        spin(0.5)
        rows = window.findChild(QObject, "deviceSpeedRows")
        self.assertEqual(rows.property("count"), 1)
        row = QMetaObject.invokeMethod(rows, "itemAt", Q_RETURN_ARG(QQuickItem), Q_ARG(int, 0))
        self.assertEqual(row.findChild(QObject, "deviceSpeed:" + MOUSE).property("value"), 1.0)
        self.assertEqual([e for e in errors if ("DeviceSpeeds.qml" in e or "InputPages.qml" in e)
                          and "not placed in the graphics scene" not in e], [])  # (the page's own, as before)
        self.engine = engine
        del app


if __name__ == "__main__":
    unittest.main()
