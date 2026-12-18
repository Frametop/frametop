"""Frametop Settings' Speed per device (device_tuning.py, DeviceTuning.qml on the Pointer page) and the
rules it saves (conf/ft_device_tuning.py), offline: a value is clamped to its range and kept off the
rules at its default, a bad one is ignored, the rows are the connected mice and the saved ones away,
only a Steam Controller's row has the pad sliders, its tuning turns into PadPointer's, a slider's
moves are saved in one edit once it rests, and the page loads with its rows and no QML warnings.
HOME is a temporary directory; nothing goes to a relay. Needs PySide6 (the page's test: Kirigami
too; the image's python3).
Run: python3 input-settings/test/test_device_tuning.py"""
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
import device_tuning as dt  # noqa: E402
import ft_device_tuning as tuning  # noqa: E402
import ft_settings  # noqa: E402  (Frametop Settings, the window the page is in)
from PySide6.QtCore import Q_ARG, Q_RETURN_ARG, QMetaObject, QObject  # noqa: E402
from PySide6.QtGui import QGuiApplication  # noqa: E402
from PySide6.QtQml import QQmlApplicationEngine  # noqa: E402
from PySide6.QtQuick import QQuickItem  # noqa: E402

PAD = "d9:32:10:db:4b:c0"
MOUSE = "usb:046d:c52b:Logitech USB Receiver"


def device(device_id, name, kinds=("mouse",), role="pointer", connected=True, pads=False):
    return {"id": device_id, "name": name, "kinds": list(kinds), "role": role, "connected": connected, "pads": pads}


def spin(seconds):
    app = QGuiApplication.instance() or QGuiApplication([])
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        app.processEvents()
        time.sleep(0.01)


def item(repeater, i):
    return QMetaObject.invokeMethod(repeater, "itemAt", Q_RETURN_ARG(QQuickItem), Q_ARG(int, i))


class Rules(unittest.TestCase):
    def test_read_clamped_and_lowercased(self):
        rules = {"devices": {PAD.upper(): {"speed": 9, "lift_ms": 62, "touch_zone": 2.5},
                             MOUSE: {"speed": 0.73, "role": "pointer"},
                             "a": {"speed": "fast"}, "b": {"speed": True}, "c": {"speed": 1.0}, "d": "junk"}}
        self.assertEqual(tuning.tunings(rules), {PAD: {"speed": tuning.SPEED.high, "lift_ms": 60},
                                                 MOUSE.lower(): {"speed": 0.75}})
        self.assertEqual(tuning.of(tuning.tunings(rules), "e"), tuning.SPEED.default)
        self.assertEqual(tuning.of(tuning.tunings(rules), PAD, tuning.SMOOTH), tuning.SMOOTH.default)
        self.assertEqual(tuning.tunings({"devices": []}), {})

    def test_put_keeps_the_role_and_takes_the_default_away(self):
        rules = {"devices": {MOUSE: {"role": "pointer", "name": "Receiver"}}}
        tuning.put(rules, MOUSE, "Other name", "speed", 1.5)
        self.assertEqual(rules["devices"][MOUSE], {"role": "pointer", "name": "Receiver", "speed": 1.5})
        tuning.put(rules, MOUSE, "", "speed", tuning.SPEED.default)
        self.assertEqual(rules["devices"][MOUSE], {"role": "pointer", "name": "Receiver"})
        tuning.put(rules, PAD, "Steam Ctrl (BT)", "lift_ms", 80)
        tuning.put(rules, PAD, "", "lift_ms", tuning.LIFT.default)
        self.assertNotIn(PAD, rules["devices"])  # nothing else saved for it: no entry left

    def test_pad_tuning_in_readings(self):
        self.assertEqual(tuning.pad({}, 0.0075), {"land": 0.025 * 65536, "guard": 6, "smooth": 0.0})
        self.assertEqual(tuning.pad({"touch_zone": 0, "lift_ms": 0, "smooth_ms": 15}, 0.0075),
                         {"land": 0.0, "guard": 0, "smooth": 2.0})


class Rows(unittest.TestCase):
    def test_connected_mice_and_saved_ones_away(self):
        devices = [device(MOUSE, "Receiver"), device(PAD, "Steam Ctrl (BT)", ("mouse", "keyboard"), "combo", pads=True),
                   device("kb", "Keyboard", ("keyboard",), "passthrough"),
                   device("away", "Away mouse", (), connected=False), device("gone", "Gone", (), connected=False)]
        rules = {"devices": {"away": {"speed": 2.0}, "kb": {"speed": 3.0}}}
        got = dt.rows(devices, rules)
        self.assertEqual([(r["id"], r["connected"], r["pads"]) for r in got],
                         [(MOUSE, True, False), (PAD, True, True), ("away", False, False)])
        self.assertEqual(got[0]["values"], {"speed": 1.0})
        self.assertEqual(got[1]["values"], {"speed": 1.0, "touch_zone": 2.5, "lift_ms": 45, "smooth_ms": 0})
        self.assertEqual(got[1]["keys"], ["speed", "touch_zone", "lift_ms", "smooth_ms"])
        self.assertEqual(dt.rows(devices, rules, {(PAD, "lift_ms"): 90})[1]["values"]["lift_ms"], 90)

    def test_a_controller_away_keeps_its_pad_sliders(self):
        got = dt.rows([device(PAD, "Steam Ctrl (BT)", (), connected=False)], {"devices": {PAD: {"lift_ms": 90}}})
        self.assertTrue(got[0]["pads"])


class Saving(unittest.TestCase):
    def test_moves_save_once_in_one_edit(self):
        QGuiApplication.instance() or QGuiApplication([])
        rules, edits = {"devices": {}}, []

        def edit(change):
            edits.append(1)
            change(rules)
        page = dt.DeviceTuning(lambda: [device(PAD, "Pad", pads=True)], lambda: rules, edit)
        for v in (1.1, 1.2, 1.35):
            page.setValue(PAD, "Pad", "speed", v)
        page.setValue(PAD, "Pad", "lift_ms", 70)
        self.assertEqual((page.rows[0]["values"]["speed"], page.rows[0]["values"]["lift_ms"]), (1.35, 70))
        self.assertEqual(edits, [])
        spin(dt.DeviceTuning.SAVE_MS / 1000 + 0.2)
        self.assertEqual(len(edits), 1)
        self.assertEqual(rules["devices"][PAD], {"speed": 1.35, "lift_ms": 70, "name": "Pad"})


class Page(unittest.TestCase):
    def test_pointer_page_rows(self):
        QGuiApplication.instance() or QGuiApplication([])
        b = fis.Backend()
        b._send = lambda text, to=fis.RELAY: True
        b._relay_ok = False
        b.notifier.setEnabled(False)
        b._nodes = [{"id": MOUSE, "name": "Receiver", "bus": "usb", "kinds": ["mouse"], "path": "/dev/input/a",
                     "role": "pointer", "grabbed": True, "uinput": False},
                    {"id": PAD, "name": "Steam Ctrl (BT) Mouse", "bus": "bluetooth", "kinds": ["mouse"],
                     "path": "/dev/input/b", "role": "pointer", "grabbed": True, "uinput": False, "pads": True}]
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
        rows = window.findChild(QObject, "deviceTuningRows")
        self.assertEqual(rows.property("count"), 2)
        found, kept = {}, []  # (kept: an item's wrapper going would take the item with it)
        for i in range(2):
            kept.append(item(rows, i))
            fields = kept[-1].findChild(QObject, "deviceTuningFields")
            for j in range(fields.property("count")):
                kept.append(item(fields, j))
                slider = next(c for c in kept[-1].children() if c.objectName().startswith("deviceTuning:"))
                found[slider.objectName()] = slider.property("value")
        self.assertEqual(found, {f"deviceTuning:{MOUSE}:speed": 1.0, f"deviceTuning:{PAD}:speed": 1.0,
                                 f"deviceTuning:{PAD}:touch_zone": 2.5, f"deviceTuning:{PAD}:lift_ms": 45,
                                 f"deviceTuning:{PAD}:smooth_ms": 0})
        self.assertEqual([e for e in errors if ("DeviceTuning.qml" in e or "InputPages.qml" in e)
                          and "not placed in the graphics scene" not in e], [])  # (the page's own, as before)
        self.engine = engine


if __name__ == "__main__":
    unittest.main()
