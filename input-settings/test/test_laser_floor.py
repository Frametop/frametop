"""Frametop Settings' Laser height limit (laser_floor.py, LaserFloor.qml on the Hands page), offline: the
view reads and writes both keys and has ft-pointer read them again, a toggle from elsewhere shows, and
the page loads with the switch and the slider. HOME is a temporary directory; nothing goes to a relay.
Needs PySide6 (the page's test: Kirigami too; the image's python3).
Run: python3 input-settings/test/test_laser_floor.py"""
import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

HOME = tempfile.mkdtemp()
os.environ["HOME"] = HOME
os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "input-settings"))
sys.path.insert(0, str(ROOT / "settings"))
import ft_input_settings as fis  # noqa: E402
import ft_settings  # noqa: E402  (Frametop Settings, the window the page is in)
import laser_floor  # noqa: E402
from PySide6.QtCore import QObject  # noqa: E402
from PySide6.QtGui import QGuiApplication  # noqa: E402
from PySide6.QtQml import QQmlApplicationEngine  # noqa: E402


class View(unittest.TestCase):
    def setUp(self):
        self.conf, self.reloads, self.changes = {}, [], []
        self.v = laser_floor.LaserFloor(read_conf=lambda: dict(self.conf), write_conf=self.conf.__setitem__,
                                        reload=lambda: self.reloads.append(1))
        self.v.changed.connect(lambda: self.changes.append(1))

    def test_set(self):
        self.assertEqual((self.v.on, self.v.cm), (False, 50))
        self.v.setOn(True)
        self.v.setCm(45)
        self.assertEqual(self.conf, {"POINTER_LASER_FLOOR": "1", "POINTER_LASER_FLOOR_CM": "45"})
        self.assertEqual((self.v.on, self.v.cm, len(self.reloads), len(self.changes)), (True, 45, 2, 2))
        self.v.setCm(500)
        self.assertEqual(self.v.cm, 80)

    def test_a_toggle_from_elsewhere_shows(self):
        self.v.refresh()
        self.assertEqual(self.changes, [])
        self.conf["POINTER_LASER_FLOOR"] = "1"
        self.v.refresh()
        self.assertEqual((self.v.on, self.changes, self.reloads), (True, [1], []))

    def test_a_toggle_the_poll_has_not_seen_stays(self):
        self.v.setOn(True)
        self.conf["POINTER_LASER_FLOOR"] = "0"   # (the palm tile, since the last poll)
        self.v.setCm(40)
        self.assertEqual((self.conf["POINTER_LASER_FLOOR"], self.v.on, self.v.cm), ("0", False, 40))
        self.conf["POINTER_LASER_FLOOR_CM"] = "55"
        self.v.setOn(True)
        self.assertEqual((self.v.on, self.v.cm), (True, 55))


class Page(unittest.TestCase):
    def test_page_loads(self):
        app = QGuiApplication.instance() or QGuiApplication([])

        class Done:
            returncode, stdout, stderr = 1, "", ""
        fis.host = lambda *cmd, timeout=20: Done()
        with mock.patch.object(fis.Backend, "_send", lambda self, text, to=fis.RELAY: True):   # (its constructor asks the relay too)
            self.page(app, fis.Backend())

    def page(self, app, b):
        errors = []
        engine = QQmlApplicationEngine()
        engine.warnings.connect(lambda ws: errors.extend(w.toString() for w in ws))
        ft_settings.load(engine, ft_settings.Settings(start="hands", backends={"input": b}))
        if not engine.rootObjects():
            self.skipTest("Frametop Settings didn't load here (no Kirigami?): " + "; ".join(errors[:3]))
        for _ in range(20):
            app.processEvents()
        self.assertEqual([e for e in errors if "LaserFloor.qml" in e], [])
        window = engine.rootObjects()[0]
        switch = window.findChild(QObject, "laserFloorSwitch")
        slider = window.findChild(QObject, "laserFloorSlider")
        self.assertEqual((switch.property("checked"), slider.property("value"), slider.property("enabled")), (False, 50, False))
        b.laserFloor.setOn(True)
        b.laserFloor.setCm(42)
        self.assertEqual((switch.property("checked"), slider.property("value"), slider.property("enabled")), (True, 42, True))


if __name__ == "__main__":
    unittest.main()
