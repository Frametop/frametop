"""Frametop Settings' Gaze page, offline: it loads without QML warnings and warns that with
controllers only, the calibration screen closes with three presses of the headset's button
(gaze/tripletap.py). HOME is a temporary directory; nothing goes to a relay. Needs PySide6 and
Kirigami (the image's python3).
Run: python3 input-settings/test/test_gaze_page.py"""
import os
import sys
import tempfile
import unittest
from pathlib import Path

os.environ["HOME"] = tempfile.mkdtemp()
os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "input-settings"))
sys.path.insert(0, str(ROOT / "settings"))
import ft_input_settings as fis  # noqa: E402
import ft_settings  # noqa: E402  (Frametop Settings, the window the page is in)
from PySide6.QtCore import QObject  # noqa: E402
from PySide6.QtGui import QGuiApplication  # noqa: E402
from PySide6.QtQml import QQmlApplicationEngine  # noqa: E402

APP = QGuiApplication.instance() or QGuiApplication([])


class Page(unittest.TestCase):
    def test_controllers_note(self):
        class Done:
            returncode, stdout, stderr = 1, "", ""
        fis.host = lambda *cmd, timeout=20: Done()
        b = fis.Backend()
        b._send = lambda text, to=fis.RELAY: True
        errors = []
        engine = QQmlApplicationEngine()
        engine.warnings.connect(lambda ws: errors.extend(w.toString() for w in ws))
        ft_settings.load(engine, ft_settings.Settings(start="gaze", backends={"input": b}))
        if not engine.rootObjects():
            self.skipTest("Frametop Settings didn't load here (no Kirigami?): " + "; ".join(errors[:3]))
        for _ in range(200):
            APP.processEvents()
        # (the page made before the window places it says so; that's every page's, not this one's)
        self.assertEqual([e for e in errors if "InputPages.qml" in e and "not placed in the graphics scene" not in e], [])
        window = engine.rootObjects()[0]
        notes = window.findChildren(QObject, "gazeControllersNote")
        texts = [n.property("text") for n in notes]
        self.assertTrue(texts)
        for text in texts:
            self.assertIn("press the aux button on the right side of the headset once to click", text)
            self.assertIn("triple-tap the aux button to close it", text)


if __name__ == "__main__":
    unittest.main()
