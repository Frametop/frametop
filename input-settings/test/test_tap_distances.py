"""Frametop Settings' Finger taps (tap_distances.py, FingerTaps.qml on the Hands page), offline: its keys
and limits agree with conf/fttaps.h and the hand controllers' defaults (chords.h), a moved press or
release writes both of a finger's keys and keeps the gap, and the page loads with a row per finger.
HOME is a temporary directory; nothing goes to a relay. Needs PySide6 (the page's test: Kirigami too;
the image's python3).
Run: python3 input-settings/test/test_tap_distances.py"""
import os
import re
import sys
import tempfile
import unittest
from pathlib import Path

HOME = tempfile.mkdtemp()
os.environ["HOME"] = HOME
os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "input-settings"))
sys.path.insert(0, str(ROOT / "settings"))
import ft_input_settings as fis  # noqa: E402
import ft_settings  # noqa: E402  (Frametop Settings, the window the page is in)
import tap_distances as td  # noqa: E402
from PySide6.QtCore import Q_ARG, Q_RETURN_ARG, QMetaObject, QObject  # noqa: E402
from PySide6.QtQuick import QQuickItem  # noqa: E402
from PySide6.QtGui import QGuiApplication  # noqa: E402
from PySide6.QtQml import QQmlApplicationEngine  # noqa: E402

FTTAPS = (ROOT / "conf" / "fttaps.h").read_text()
CHORDS = (ROOT / "pointer" / "driver" / "hands" / "chords.h").read_text()


class Agrees(unittest.TestCase):
    def test_limits_match_fttaps(self):
        limits = dict(re.findall(r"k(PressMin|PressMax|ReleaseMax|Gap) = ([0-9.]+)", FTTAPS))
        self.assertEqual({k: round(float(v) * 1000) for k, v in limits.items()},
                         {"PressMin": td.PRESS_MIN, "PressMax": td.PRESS_MAX, "ReleaseMax": td.RELEASE_MAX, "Gap": td.GAP})
        self.assertEqual(re.search(r"kFingerKey\[kFingers\] = \{([^}]*)\}", FTTAPS).group(1).replace('"', "").split(", "),
                         [f for f, _ in td.FINGERS])

    def test_defaults_match_the_hand_controllers(self):
        begin = re.search(r"double begin_m\[4\] = \{([0-9.]+),", CHORDS).group(1)
        end = re.search(r"end_m\[4\] = \{([0-9.]+),", CHORDS).group(1)
        self.assertEqual((round(float(begin) * 1000), round(float(end) * 1000)), (td.DEFAULT_PRESS, td.DEFAULT_RELEASE))


class Values(unittest.TestCase):
    def test_unset_is_the_default(self):
        self.assertEqual(td.distances({}, "INDEX"), (td.DEFAULT_PRESS, td.DEFAULT_RELEASE))
        self.assertEqual(td.distances({"HANDS_TAP_RING_PRESS": "nope"}, "RING"), (td.DEFAULT_PRESS, td.DEFAULT_RELEASE))

    def test_a_press_writes_both_and_pushes_the_release_out(self):
        out = td.writes({}, "MIDDLE", "press", 38)
        self.assertEqual(out, {"HANDS_TAP_MIDDLE_PRESS": "0.038", "HANDS_TAP_MIDDLE_RELEASE": "0.042"})

    def test_a_release_pulls_the_press_in(self):
        conf = {"HANDS_TAP_INDEX_PRESS": "0.03", "HANDS_TAP_INDEX_RELEASE": "0.05"}
        self.assertEqual(td.writes(conf, "INDEX", "release", 20),
                         {"HANDS_TAP_INDEX_PRESS": "0.016", "HANDS_TAP_INDEX_RELEASE": "0.02"})

    def test_limits(self):
        self.assertEqual(td.writes({}, "LITTLE", "press", 1)["HANDS_TAP_LITTLE_PRESS"], "0.008")
        self.assertEqual(td.writes({}, "LITTLE", "release", 500)["HANDS_TAP_LITTLE_RELEASE"], "0.08")


class View(unittest.TestCase):
    def setUp(self):
        self.conf, self.said = {}, []
        self.v = td.TapDistances(read_conf=lambda: dict(self.conf), write_conf=self.conf.__setitem__,
                                 say=lambda text, problem: self.said.append(text))
        self.changes = []
        self.v.changed.connect(lambda: self.changes.append(1))

    def test_set_and_reset(self):
        self.v.setTap("RING", "release", 30)
        self.assertEqual(self.conf, {"HANDS_TAP_RING_PRESS": "0.022", "HANDS_TAP_RING_RELEASE": "0.03"})
        self.assertEqual(self.changes, [], "the press didn't move: the rows aren't rebuilt mid-drag")
        self.v.setTap("RING", "press", 28)
        self.assertEqual(self.changes, [1], "the release moved with it")
        self.assertEqual([r["release"] for r in self.v.fingers if r["finger"] == "RING"], [32])
        self.v.setTap("THUMB", "press", 10)
        self.v.setTap("RING", "sideways", 10)
        self.assertEqual(len(self.conf), 2)
        self.v.reset()
        self.assertEqual({r["finger"]: (r["press"], r["release"]) for r in self.v.fingers},
                         {f: (td.DEFAULT_PRESS, td.DEFAULT_RELEASE) for f, _ in td.FINGERS})


class Page(unittest.TestCase):
    def test_page_loads(self):
        app = QGuiApplication.instance() or QGuiApplication([])

        class Done:
            returncode, stdout, stderr = 1, "", ""
        fis.host = lambda *cmd, timeout=20: Done()
        b = fis.Backend()
        b._send = lambda text, to=fis.RELAY: True
        errors = []
        engine = QQmlApplicationEngine()
        engine.warnings.connect(lambda ws: errors.extend(w.toString() for w in ws))
        ft_settings.load(engine, ft_settings.Settings(start="hands", backends={"input": b}))
        if not engine.rootObjects():
            self.skipTest("Frametop Settings didn't load here (no Kirigami?): " + "; ".join(errors[:3]))
        for _ in range(20):
            app.processEvents()
        self.assertEqual([e for e in errors if "FingerTaps.qml" in e], [])
        window = engine.rootObjects()[0]
        rows = window.findChild(QObject, "fingerTapRows")
        self.assertEqual(rows.property("count"), len(td.FINGERS))
        middle = QMetaObject.invokeMethod(rows, "itemAt", Q_RETURN_ARG(QQuickItem), Q_ARG(int, 1))
        press = middle.findChild(QObject, "tapPress_MIDDLE")
        self.assertIsNotNone(press)
        self.assertEqual(press.property("value"), td.DEFAULT_PRESS)
        little = QMetaObject.invokeMethod(rows, "itemAt", Q_RETURN_ARG(QQuickItem), Q_ARG(int, 3))
        self.assertEqual(little.findChild(QObject, "tapRelease_LITTLE").property("value"), td.DEFAULT_RELEASE)


if __name__ == "__main__":
    unittest.main()
