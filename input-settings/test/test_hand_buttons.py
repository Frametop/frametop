"""Frametop Settings' Hand buttons (hand_buttons.py, HandButtons.qml on the Hands page), offline:
reading hand-buttons.conf the way the ft_pointer driver does (pointer/driver/hands/buttonmap.h,
whose defaults and button names it must agree with), changing one chord while keeping comments
and one-hand lines, one stick per hand, the HANDS_CONTROLLERS switch, and the page loading with a
picker per chord. HOME is a temporary directory; nothing goes to a relay. Needs PySide6 (the
page's test: Kirigami too; the image's python3).
Run: python3 input-settings/test/test_hand_buttons.py"""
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
import hand_buttons as hb  # noqa: E402
from PySide6.QtCore import Q_ARG, Q_RETURN_ARG, QMetaObject, QObject  # noqa: E402
from PySide6.QtQuick import QQuickItem  # noqa: E402
from PySide6.QtGui import QGuiApplication  # noqa: E402
from PySide6.QtQml import QQmlApplicationEngine  # noqa: E402

BUTTONMAP = (ROOT / "pointer" / "driver" / "hands" / "buttonmap.h").read_text()


class File(unittest.TestCase):
    def test_agrees_with_the_driver(self):
        block = re.search(r"kDefaultMap =\n((?:\s*\"[^\"]*\"\n?)+);", BUTTONMAP).group(1)
        lines = re.findall(r"\"([^\"]*)\\n\"", block)
        self.assertEqual(dict(line.split(" = ") for line in lines), hb.DEFAULTS)
        names = set(re.findall(r"\{\"(\w+)\", Btn::", BUTTONMAP))
        self.assertLessEqual({b for b, _ in hb.BUTTONS}, names)
        self.assertIn("ParseButtonMap", BUTTONMAP)

    def test_chords(self):
        self.assertEqual(hb.chord_of("Pinky + Index"), "index+little")
        self.assertEqual(hb.chord_of("fist"), "fist")
        self.assertIsNone(hb.chord_of("index+index"))
        self.assertIsNone(hb.chord_of("thumb"))
        self.assertIsNone(hb.chord_of(""))

    def test_read_over_the_defaults(self):
        self.assertEqual(hb.read(""), hb.DEFAULTS)
        got = hb.read("# mine\nmiddle = bumper  # mine too\nleft.ring = view\nring = nope\nfist = stick\n")
        self.assertEqual(got["middle"], "bumper")
        self.assertEqual(got["ring"], "secondary")   # one-hand, unknown and fist-stick lines: not the page's
        self.assertEqual(got["fist"], "grip")
        moved = hb.read("ring+little = stick\n")
        self.assertEqual((moved["ring+little"], moved["index+middle"]), ("stick", "none"))

    def test_put_keeps_the_rest(self):
        text = "# mine\nright.middle = x\nmiddle = bumper\nring = grip\nmiddle = trigger\n"
        out = hb.put(text, "Middle", "menu")
        self.assertEqual(out, "# mine\nright.middle = x\nring = grip\nmiddle = menu\n")
        self.assertTrue(hb.one_handed(out))
        self.assertEqual(hb.read(out)["middle"], "menu")
        self.assertTrue(hb.put("", "index", "grip").startswith(hb.HEADER))

    def test_one_stick(self):
        out = hb.put("", "middle+ring", "stick")
        self.assertIn("index+middle = none\n", out)
        got = hb.read(out)
        self.assertEqual([c for c, b in got.items() if b == "stick"], ["middle+ring"])
        out = hb.put(out, "index", "stick")
        self.assertEqual([c for c, b in hb.read(out).items() if b == "stick"], ["index"])
        self.assertEqual(out.count("stick"), 1)

    def test_put_refuses(self):
        for chord, button in (("fist", "stick"), ("thumb", "grip"), ("index", "a")):
            with self.assertRaises(ValueError):
                hb.put("", chord, button)

    def test_save_is_whole(self):
        path = os.path.join(HOME, "new", "hand-buttons.conf")
        hb.save("index = grip\n", path)
        self.assertEqual(hb.load(path), "index = grip\n")
        self.assertEqual(os.listdir(os.path.dirname(path)), ["hand-buttons.conf"])


class Object(unittest.TestCase):
    def setUp(self):
        self.conf, self.said, self.reloads = {}, [], []
        self.path = os.path.join(tempfile.mkdtemp(dir=HOME), "hand-buttons.conf")
        self.v = hb.HandButtons(read_conf=lambda: dict(self.conf), write_conf=self.conf.__setitem__,
                                reload=lambda: self.reloads.append(1), say=lambda t, bad: self.said.append((t, bad)),
                                path=self.path, guide_path=os.path.join(os.path.dirname(self.path), "rt", "pose-guide"))

    def test_pose_and_guide(self):
        QGuiApplication.instance() or QGuiApplication([])   # (the guide's timer needs one)
        self.assertEqual([p["value"] for p in self.v.pose], [0] * 6)
        self.v.setPose("HANDS_GAME_TILT", 25)
        self.v.setPose("HANDS_GAME_ROLL", -400)   # held to the range: 180 degrees
        self.v.setPose("HANDS_GAME_UP", 300)      # ...200 mm
        self.v.setPose("HANDS_GAME_FORWARD", -35)
        self.v.setPose("HOME", 3)                 # not one of the page's
        self.assertEqual(self.conf, {"HANDS_GAME_TILT": "25", "HANDS_GAME_ROLL": "-180", "HANDS_GAME_UP": "200",
                                     "HANDS_GAME_FORWARD": "-35"})
        self.assertEqual([p["value"] for p in self.v.pose], [25, 0, -180, -35, 0, 200])
        self.assertEqual([p["unit"] for p in self.v.pose], ["°"] * 3 + ["mm"] * 3)
        self.v.resetPose()
        self.assertEqual([p["value"] for p in self.v.pose], [0] * 6)
        self.assertFalse(self.v.guide)
        self.v.setGuide(True)
        self.assertTrue(self.v.guide and self.v._guide_timer.isActive())
        self.v.setGuide(False)
        self.assertFalse(self.v.guide or self.v._guide_timer.isActive())
        # a flag a Settings that died left long ago: down, and a new Settings doesn't bring it back
        self.v.setGuide(True)
        self.v._guide_timer.stop()
        old = os.path.getmtime(self.v._guide_path) - hb.GUIDE_STALE_S - 1
        os.utime(self.v._guide_path, (old, old))
        self.assertFalse(self.v.guide)
        again = hb.HandButtons(read_conf=dict, write_conf=lambda k, v: None, reload=lambda: None,
                               say=lambda t, bad: None, path=self.path, guide_path=self.v._guide_path)
        self.assertFalse(again.guide or again._guide_timer.isActive())

    def test_switch(self):
        self.assertTrue(self.v.on)   # on unless 0
        self.v.setOn(False)
        self.assertEqual((self.conf, self.v.on, len(self.reloads)), ({"HANDS_CONTROLLERS": "0"}, False, 1))
        self.v.setOn(True)
        self.assertEqual((self.conf["HANDS_CONTROLLERS"], self.v.on), ("1", True))

    def test_mapped_chords(self):
        rows = self.v.mapped
        self.assertEqual([(r["key"], r["choices"][r["index"]]["value"]) for r in rows],
                         [("HANDS_MAPPED", "both"), ("HANDS_MAPPED_GAMES", "game")])
        self.v.setMapped("HANDS_MAPPED", "frametop")
        self.v.setMapped("HANDS_MAPPED_GAMES", "both")
        self.v.setMapped("HANDS_MAPPED", "game")   # not one of its choices
        self.v.setMapped("HOME", "both")
        self.assertEqual((self.conf, len(self.reloads)), ({"HANDS_MAPPED": "frametop", "HANDS_MAPPED_GAMES": "both"}, 2))
        self.assertEqual([r["index"] for r in self.v.mapped], [1, 1])

    def test_touches_meet(self):
        """On unless 0, as the driver reads HANDS_TOUCH_MEET (ft_conf::Double(..., 1) != 0), and no reload:
        the driver reads frametop.conf itself."""
        for value, on in (("", True), ("1", True), ("0", False), ("0.0", False), ("2", True), ("odd", True)):
            self.assertEqual(hb.touch_meet({"HANDS_TOUCH_MEET": value}), on, value)
        self.assertTrue(self.v.touchMeet)
        self.v.setTouchMeet(False)
        self.assertEqual((self.conf, self.v.touchMeet, self.reloads), ({"HANDS_TOUCH_MEET": "0"}, False, []))
        self.v.setTouchMeet(True)
        self.assertEqual((self.conf["HANDS_TOUCH_MEET"], self.v.touchMeet), ("1", True))
        self.assertEqual(self.said, [("Fingers in games: as tracked", False), ("Touches meet on an avatar's hand", False)])

    def test_rows_and_set(self):
        rows = {r["chord"]: r for r in self.v.rows}
        self.assertEqual(len(rows), len(hb.CHORDS))
        self.assertEqual((rows["index"]["button"], rows["ring+little"]["button"]), ("trigger", "none"))
        self.assertEqual(self.v.buttons[rows["middle"]["index"]]["value"], "primary")
        self.assertFalse(rows["fist"]["stickOk"])
        self.v.setButton("ring+little", "system")
        self.assertEqual(hb.load(self.path).splitlines()[-1], "ring+little = system")
        self.assertEqual({r["chord"]: r["button"] for r in self.v.rows}["ring+little"], "system")
        self.v.setButton("fist", "stick")
        self.assertEqual(self.said[-1], ("A fist can't be the thumbstick.", True))
        self.assertNotIn("fist", hb.load(self.path))
        self.v.resetButtons()
        self.assertFalse(os.path.exists(self.path))
        self.assertEqual({r["chord"]: r["button"] for r in self.v.rows if r["button"] != "none"}, hb.DEFAULTS)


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
        self.assertEqual([e for e in errors if "HandButtons.qml" in e], [])
        window = engine.rootObjects()[0]
        self.assertIsNotNone(window.findChild(QObject, "handControllersSwitch"))
        rows = window.findChild(QObject, "handButtonsRows")
        self.assertEqual(rows.property("count"), len(hb.CHORDS))
        at = [c for c, _ in hb.CHORDS].index("index+middle")
        pick = QMetaObject.invokeMethod(rows, "itemAt", Q_RETURN_ARG(QQuickItem), Q_ARG(int, at))
        self.assertEqual(pick.objectName(), "handButton_index+middle")
        self.assertEqual(pick.property("currentText"), dict(hb.BUTTONS)["stick"])
        self.assertIsNotNone(window.findChild(QObject, "poseGuideSwitch"))
        touch = window.findChild(QObject, "touchMeetSwitch")
        self.assertEqual(touch.property("checked"), b.handButtons.touchMeet)
        self.assertEqual(window.findChild(QObject, "handPoseRows").property("count"), len(hb.POSE))


if __name__ == "__main__":
    unittest.main()
