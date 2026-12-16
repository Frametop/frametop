"""Frametop Settings' Hands page: the lazy susan's distance (SCREEN_SPIN_DISTANCE) read, kept in
range, written to frametop.conf and sent to ft-screens, the 60 fps switch (hands/handsrate.py: its
state and warning, and the command it runs on the host), and the page loading with its slider. HOME is a
temporary directory; nothing goes to the host. Needs PySide6 and Kirigami (the image's python3).
Run: python3 input-settings/test/test_hands_page.py"""
import os
import re
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path

HOME = tempfile.mkdtemp()
os.environ["HOME"] = HOME
os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "input-settings"))
sys.path.insert(0, str(ROOT / "settings"))
import ft_input_settings as fis  # noqa: E402
import ft_settings  # noqa: E402  (Frametop Settings, the window these pages are in)
from PySide6.QtCore import QObject  # noqa: E402
from PySide6.QtGui import QGuiApplication  # noqa: E402
from PySide6.QtQml import QQmlApplicationEngine  # noqa: E402


class Done:
    returncode, stdout, stderr = 1, "", ""


fis.host = lambda *cmd, timeout=20: Done()


class Page(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QGuiApplication.instance() or QGuiApplication([])
        cls.b = fis.Backend()
        cls.sent = []
        cls.b._send = lambda text, to=fis.RELAY: cls.sent.append((text, to)) or True

    def setUp(self):
        os.makedirs(os.path.dirname(fis.CONF_PATH), exist_ok=True)
        with open(fis.CONF_PATH, "w") as f:
            f.write("# mine\nSCREEN_SPIN_BRING=1\n")
        self.sent.clear()

    def test_distance_default_and_range(self):
        self.assertEqual(self.b.spinDistance, 1.0)
        fis.write_conf_value("SCREEN_SPIN_DISTANCE", "0.5")   # nearer than frunner's spot: 0.9
        self.assertEqual(self.b.spinDistance, 0.9)
        fis.write_conf_value("SCREEN_SPIN_DISTANCE", "nope")
        self.assertEqual(self.b.spinDistance, 1.0)
        r = self.b.spinDistanceRange
        self.assertEqual((r["min"], r["max"], r["default"]), (0.9, 3.0, 1.0))

    def test_set_writes_and_sends(self):
        self.b.setSpinDistance(1.35)
        self.assertEqual(fis.read_conf()["SCREEN_SPIN_DISTANCE"], "1.35")
        self.assertEqual(self.sent[-1], ("spindistance 1.35", fis.SCREENS))
        self.assertEqual(self.b.spinDistance, 1.35)
        self.b.setSpinDistance(9)
        self.assertEqual(self.sent[-1][0], "spindistance 3")
        self.assertIn("# mine", Path(fis.CONF_PATH).read_text())

    def test_sweep_head_turn(self):
        self.assertEqual(self.b.sweepHeadTurn, 40)
        self.b.setSweepHeadTurn(62.4)
        self.assertEqual(fis.read_conf()["HANDS_SWEEP_HEAD_TURN"], "62")
        self.assertEqual(self.sent[-1], ("handsetting HANDS_SWEEP_HEAD_TURN 62", fis.SCREENS))
        self.b.setSweepHeadTurn(500)
        self.assertEqual(self.sent[-1][0], "handsetting HANDS_SWEEP_HEAD_TURN 120")
        fis.write_conf_value("HANDS_SWEEP_HEAD_TURN", "nope")
        self.assertEqual(self.b.sweepHeadTurn, 40)

    def test_palm_menu_angles(self):
        show, hide = "HANDS_PALM_MENU_SHOW_DEG", "HANDS_PALM_MENU_HIDE_DEG"
        self.assertEqual(self.b.palmAngles, {"show": 10, "hide": 32})
        self.b.setPalmAngle("show", 20.4)
        self.assertEqual(fis.read_conf()[show], "20")
        self.assertNotIn(hide, fis.read_conf())
        self.assertEqual(self.sent, [(f"handsetting {show} 20", fis.SCREENS)])
        # opening wider than it closes takes the closing angle along, and the other way round
        self.b.setPalmAngle("show", 500)
        self.assertEqual(self.b.palmAngles, {"show": 60, "hide": 60})
        self.assertEqual([t for t, _to in self.sent[-2:]], [f"handsetting {show} 60", f"handsetting {hide} 60"])
        self.b.setPalmAngle("hide", 15)
        self.assertEqual(self.b.palmAngles, {"show": 15, "hide": 15})
        self.b.setPalmAngle("hide", 75)
        self.assertEqual(self.b.palmAngles, {"show": 15, "hide": 75})
        self.sent.clear()
        self.b.setPalmAngle("sideways", 30)
        self.assertEqual(self.sent, [])
        # edited by hand: kept in range, and never hidden at an angle that shows it
        fis.write_conf_value(show, "nope")
        fis.write_conf_value(hide, "2")
        self.assertEqual(self.b.palmAngles, {"show": 10, "hide": 10})

    def test_grab_that(self):
        hold, pull, turn = "HANDS_GRAB_THAT_HOLD_MS", "HANDS_GRAB_THAT_PULL_MS", "HANDS_GRAB_THAT_TURN"
        self.assertEqual(self.b.grabThat, {"hold": 200, "pull": 800, "turn": True})
        self.b.setGrabTime("hold", 349.6)
        self.b.setGrabTime("pull", 9000)
        self.b.setGrabTurn(False)
        conf = fis.read_conf()
        self.assertEqual((conf[hold], conf[pull], conf[turn]), ("350", "2000", "0"))
        self.assertEqual(self.sent, [(f"handsetting {hold} 350", fis.SCREENS), (f"handsetting {pull} 2000", fis.SCREENS),
                                     (f"handsetting {turn} 0", fis.SCREENS)])
        self.assertEqual(self.b.grabThat, {"hold": 350, "pull": 2000, "turn": False})
        self.b.setGrabTime("sideways", 300)
        self.assertEqual(len(self.sent), 3)
        # edited by hand, not a number in range: the default, as ft-screens takes it
        fis.write_conf_value(hold, "nope")
        fis.write_conf_value(pull, "20")
        self.assertEqual((self.b.grabThat["hold"], self.b.grabThat["pull"]), (200, 800))
        fis.write_conf_value(hold, "1_500")
        self.assertEqual(self.b.grabThat["hold"], 200)
        fis.write_conf_value(hold, "nan")
        fis.write_conf_value(pull, "2000")
        self.assertEqual((self.b.grabThat["hold"], self.b.grabThat["pull"]), (200, 2000))
        # the defaults and ranges are ft-screens' own (screens/grabthat.h)
        header = (ROOT / "screens" / "grabthat.h").read_text()
        for which, field, least, most in (("hold", "armMs", "kArmMsMin", "kArmMsMax"), ("pull", "closeMs", "kCloseMsMin", "kCloseMsMax")):
            _key, default, low, high = fis.GRAB_TIMES[which]
            self.assertEqual(float(re.search(rf"double {field} = (\d+)", header)[1]), default)
            self.assertEqual(low, float(re.search(rf"{least} = (\d+)", header)[1]))
            self.assertEqual(high, float(re.search(rf"{most} = (\d+)", header)[1]))

    def test_pinch_scroll_switch(self):
        self.assertFalse(self.b.pinchScrollInverted)
        self.b.setPinchScrollInverted(True)
        conf = fis.read_conf()
        self.assertEqual((conf["POINTER_RAY_SCROLL"], conf["POINTER_GAZE_SCROLL"]), ("-1", "-1"))
        self.assertEqual(self.sent[-1], ("reload", fis.HELPER))
        self.assertTrue(self.b.pinchScrollInverted)
        self.b.setPinchScrollInverted(False)
        self.assertFalse(self.b.pinchScrollInverted)
        self.assertEqual(fis.read_conf()["POINTER_RAY_SCROLL"], "1")
        self.b.setPinchScrollSpeed(50)
        self.assertEqual(self.b.pinchScrollSpeed, 50)
        self.assertEqual(fis.read_conf()["POINTER_RAY_SCROLL"], "0.5")
        self.assertEqual(self.sent[-1], ("reload", fis.HELPER))
        self.b.setPinchScrollSpeed(100)

    def test_camera_hands_through_the_backend(self):
        # The page's real-hand passthrough (camera_hands.py): the switch tells ft-handview, a slider too.
        # On by default (an unset HANDS_VIEW_MODEL is camera), so off comes first here.
        hands = self.b.cameraHands
        self.assertTrue(hands.on)
        hands.setOn(False)
        self.assertEqual(self.sent[-1], ("model ultraleap", fis.HANDVIEW))
        self.assertFalse(hands.on)
        hands.setOn(True)
        self.assertEqual(self.sent[-1], ("model camera", fis.HANDVIEW))
        self.assertEqual(fis.read_conf()["HANDS_VIEW_MODEL"], "camera")
        hands.setColour(False)
        self.assertEqual(self.sent[-1], ("camera colour off", fis.HANDVIEW))
        self.assertEqual(fis.read_conf()["HANDS_VIEW_COLOR"], "0")
        hands.setColour(True)
        self.assertEqual(self.sent[-1], ("camera colour on", fis.HANDVIEW))
        self.assertEqual(fis.read_conf()["HANDS_VIEW_COLOR"], "1")
        hands.setLook("grow", 4)
        self.assertEqual(self.sent[-1], ("camera grow 4", fis.HANDVIEW))
        self.assertIn("# mine", Path(fis.CONF_PATH).read_text())

    def test_rate_switch_shows_the_camera_mode_and_runs_handsrate(self):
        # Off until the cameras are in the 60 Hz mode; the warning about head tracking always there. The switch runs handsrate.py on the host with --now, shows what was asked while it
        # runs, says what handsrate.py said, and stays busy for RATE_COOLDOWN after (each switch
        # stops XRService, and SteamVR gives up on one that stops too often).
        self.assertTrue(fis.handsrate.XR_PATH.startswith(HOME + os.sep))   # the files below are the test's
        self.addCleanup(setattr, fis, "RATE_COOLDOWN", fis.RATE_COOLDOWN)
        fis.RATE_COOLDOWN = 0.3
        st = self.b.handsRate
        self.assertEqual((st["on"], st["busy"], st["note"]), (False, False, ""))
        self.assertIn("head tracking", st["warning"])
        self.assertIn("controllers keep tracking", st["warning"])
        fis.handsrate.write_cameras(fis.handsrate.HIGH)
        self.addCleanup(fis.handsrate.write_cameras, {})
        self.assertTrue(self.b.handsRate["on"])
        self.assertIn("HANDS_FULL_RATE", self.b.handsRate["note"])   # the cameras alone: it says so

        class Ran:
            returncode, stdout, stderr = 0, "Smoother hands mode off.\n", ""
        ran, said, seen = [], [], []

        def host(*cmd, timeout=20):
            ran.append(cmd)
            seen.append(dict(self.b.handsRate, timeout=timeout))   # while it runs
            return Ran()
        old, fis.host = fis.host, host
        self.addCleanup(setattr, fis, "host", old)
        self.b.message.connect(lambda text, bad: said.append((text, bad)))
        self.b.setHandsRate(False)
        for _ in range(200):
            self.app.processEvents()
            if said:
                break
            time.sleep(0.01)
        self.assertEqual(ran, [("python3", fis.HANDSRATE, "off", "--now")])
        self.assertEqual((seen[0]["on"], seen[0]["busy"], seen[0]["switching"]), (False, True, True))
        self.assertEqual(seen[0]["timeout"], 2 * fis.handsrate.RESTART_WAIT)   # room for its wait for SteamVR
        self.assertEqual(said, [("Smoother hands mode off.", False)])
        st = self.b.handsRate
        self.assertEqual((st["on"], st["busy"], st["switching"]), (True, True, False))   # what the files say again; still held
        self.b.setHandsRate(False)                               # held: this one doesn't run
        for _ in range(200):
            self.app.processEvents()
            if not self.b.handsRate["busy"]:
                break
            time.sleep(0.01)
        self.assertFalse(self.b.handsRate["busy"])
        self.assertEqual(len(ran), 1)

    def test_npu_choice_shows_the_setting_and_runs_handsnpu(self):
        # The NPU unless HANDS_NPU says the CPU; whether its service is there is handsnpu's to say
        # (none in the test's folders). The choice runs handsnpu.py on the host with --now, shows
        # what was asked while it runs, and says what handsnpu.py said.
        self.addCleanup(setattr, fis.handsnpu, "ROOTS", fis.handsnpu.ROOTS)
        fis.handsnpu.ROOTS = (os.path.join(HOME, "no-run"),)
        st = self.b.handsNpu
        self.assertEqual((st["npu"], st["available"], st["busy"]), (True, False, False))
        self.assertIn("uses the CPU", st["note"])
        fis.write_conf_value("HANDS_NPU", "0")
        self.assertEqual((self.b.handsNpu["npu"], self.b.handsNpu["note"]), (False, ""))

        class Ran:
            returncode, stdout, stderr = 0, "Hand tracking uses the NPU when it's there.\n", ""
        ran, said, seen = [], [], []

        def host(*cmd, timeout=20):
            ran.append(cmd)
            seen.append(self.b.handsNpu)   # while it runs
            return Ran()
        old, fis.host = fis.host, host
        self.addCleanup(setattr, fis, "host", old)
        self.b.message.connect(lambda text, bad: said.append((text, bad)))
        self.b.setHandsNpu(False)   # the choice it shows already: nothing runs (no restart for nothing)
        self.assertEqual((ran, self.b.handsNpu["busy"]), ([], False))
        fis.write_conf_value("HANDS_NPU", "auto")   # ...and the NPU row while it reads the NPU
        self.b.setHandsNpu(True)
        self.assertEqual((ran, self.b.handsNpu["busy"]), ([], False))
        fis.write_conf_value("HANDS_NPU", "0")
        self.b.setHandsNpu(True)
        for _ in range(200):
            self.app.processEvents()
            if said and not self.b.handsNpu["busy"]:
                break
            time.sleep(0.01)
        self.assertEqual(ran, [("python3", fis.HANDSNPU, "npu", "--now")])
        self.assertEqual((seen[0]["npu"], seen[0]["busy"]), (True, True))
        self.assertEqual(said, [("Hand tracking uses the NPU when it's there.", False)])
        self.assertFalse(self.b.handsNpu["npu"])   # what the file says again (the made-up host wrote nothing)

    def test_rate_switch_says_what_went_wrong(self):
        class Failed:
            returncode, stdout = 1, ""
            stderr = "handsrate: The settings are written, but ft-hands couldn't be restarted (no bus)\n"
        said = []
        old, fis.host, cool, fis.RATE_COOLDOWN = fis.host, lambda *cmd, timeout=20: Failed(), fis.RATE_COOLDOWN, 0
        self.addCleanup(setattr, fis, "host", old)
        self.addCleanup(setattr, fis, "RATE_COOLDOWN", cool)
        self.b.message.connect(lambda text, bad: said.append((text, bad)))
        self.b.setHandsRate(True)
        for _ in range(200):
            self.app.processEvents()
            if said and not self.b.handsRate["busy"]:
                break
            time.sleep(0.01)
        self.assertEqual(said[-1], ("Smoother hands mode: handsrate: The settings are written, but ft-hands "
                                    "couldn't be restarted (no bus)", True))
        self.assertFalse(self.b.handsRate["on"])   # the fake host wrote nothing: the switch shows the files

    def test_rate_switch_frees_itself_when_the_host_call_breaks(self):
        def host(*cmd, timeout=20):
            raise RuntimeError("no host")
        broke = []
        old, fis.host, hook, threading.excepthook = fis.host, host, threading.excepthook, broke.append
        self.addCleanup(setattr, fis, "host", old)
        self.addCleanup(setattr, threading, "excepthook", hook)
        self.b.setHandsRate(True)
        for _ in range(200):
            self.app.processEvents()
            if broke and not self.b.handsRate["busy"]:
                break
            time.sleep(0.01)
        self.assertEqual(str(broke[0].exc_value), "no host")
        self.assertFalse(self.b.handsRate["busy"])   # not held for good: the switch can be used again

    def test_page_loads(self):
        errors = []
        engine = QQmlApplicationEngine()
        engine.warnings.connect(lambda ws: errors.extend(w.toString() for w in ws))
        settings = ft_settings.Settings(start="hands", backends={"input": self.b})
        ft_settings.load(engine, settings)
        if not engine.rootObjects():
            self.skipTest("Frametop Settings didn't load here (no Kirigami?): " + "; ".join(errors[:3]))
        for _ in range(20):
            self.app.processEvents()
        lines = (ROOT / "input-settings" / "InputPages.qml").read_text().split("\n")
        first = next(i for i, t in enumerate(lines) if "id: handsPage" in t) + 1
        last = next(i for i in range(first, len(lines)) if "// ------" in lines[i]) + 1
        mine = [e for e in errors if (any(f"InputPages.qml:{n}:" in e for n in range(first - 1, last + 1)) or "CameraHands.qml" in e or "CameraSync.qml" in e)
                and "not placed in the graphics scene" not in e]
        self.assertEqual(mine, [])
        # The 60 fps switch turns on only where hand tracking is installed and on (the host said
        # nothing here, so it isn't), and turns off wherever the cameras' mode is on.

        window = engine.rootObjects()[0]   # held: PySide drops a found child's wrapper with its parent's
        for name in ("cameraHandsSwitch", "cameraHandsFit", "cameraHandsRecord", "cameraHandsArmSwitch", "cameraHandsGuideSwitch",
                     "cameraHandsTightSwitch", "cameraHandsMarginSlider", "cameraHandsGrowSlider", "cameraHandsSoftSlider", "cameraHandsBrightSlider",
                     "cameraSyncText", "cameraSyncButton", "pinchScrollSpeedSlider"):
            self.assertIsNotNone(window.findChild(QObject, name), name)   # (CameraHands.qml and CameraSync.qml, in their form rows)

        colour = window.findChild(QObject, "cameraHandsColourSwitch")
        self.assertTrue(colour.property("enabled"))
        self.b.cameraHands.setColour(False)
        self.assertFalse(colour.property("checked"))
        self.assertIn("stay black and white", window.findChild(QObject, "cameraHandsColourNote").property("text"))
        self.b.cameraHands.setColour(True)
        self.assertTrue(colour.property("checked"))
        edge = window.findChild(QObject, "cameraHandsGrowSlider")
        margin = window.findChild(QObject, "cameraHandsMarginSlider")
        self.assertTrue(edge.property("visible"))
        self.assertFalse(margin.property("visible"))
        self.b.cameraHands.setTight(False)
        self.assertFalse(edge.property("visible"))
        self.assertTrue(margin.property("visible"))
        self.b.cameraHands.setTight(True)

        def enabled(installed, mode, cameras):
            self.b._hands_refreshing = True   # the page's timer doesn't ask the host again meanwhile
            self.b._hands = {"installed": installed}
            fis.write_conf_value("HANDS_MODE", mode)
            fis.handsrate.write_cameras(cameras)
            self.b.handsChanged.emit()
            for _ in range(5):
                self.app.processEvents()
            switch = window.findChild(QObject, "handsRateSwitch")
            self.assertIsNotNone(switch)
            return switch.property("enabled"), switch.property("checked")

        def note():
            return window.findChild(QObject, "handsRateNote").property("text")
        self.addCleanup(fis.handsrate.write_cameras, {})
        self.addCleanup(setattr, self.b, "_hands_refreshing", False)
        self.assertTrue(fis.handsrate.XR_PATH.startswith(HOME + os.sep))
        self.assertEqual(enabled(False, "frametop", {}), (False, False))
        self.assertEqual(note(), "It needs hand tracking, which isn't installed.")
        self.assertEqual(enabled(True, "off", {}), (False, False))
        self.assertEqual(note(), "It needs hand tracking: turn that on above first.")
        self.assertEqual(enabled(True, "frametop", {}), (True, False))
        self.assertEqual(note(), "")
        # Toggling Smoother hands mode ON opens the warning confirmation dialog without enabling yet;
        # cancelling leaves it off, confirming runs handsrate on; toggling OFF asks too (the displays can
        # go dark for up to a minute), and runs handsrate off only once confirmed.
        class Ran:
            returncode, stdout, stderr = 0, "ok\n", ""
        ran = []
        old_host, fis.host = fis.host, lambda *cmd, timeout=20: (ran.append(cmd), Ran())[1]
        old_cd, fis.RATE_COOLDOWN = fis.RATE_COOLDOWN, 0.02
        self.addCleanup(setattr, fis, "host", old_host)
        self.addCleanup(setattr, fis, "RATE_COOLDOWN", old_cd)

        def wait_free():
            for _ in range(100):
                self.app.processEvents()
                if not self.b.handsRate["busy"]:
                    break
                time.sleep(0.01)

        switch = window.findChild(QObject, "handsRateSwitch")
        dialog = window.findChild(QObject, "handsRateConfirmDialog")
        confirm = window.findChild(QObject, "handsRateConfirmAction")
        cancel = window.findChild(QObject, "handsRateCancelAction")
        self.assertIsNotNone(dialog)
        self.assertIsNotNone(confirm)
        self.assertIsNotNone(cancel)
        self.assertIn("controllers keep tracking", dialog.property("subtitle"))
        self.assertEqual(dialog.property("title"), "Turn on Smoother hands mode?")
        self.assertEqual(window.findChild(QObject, "handsRateOffDialog").property("title"),
                         "Turn off Smoother hands mode?")
        switch.setProperty("checked", True)
        switch.toggled.emit()
        for _ in range(5):
            self.app.processEvents()
        self.assertTrue(dialog.property("visible"))
        self.assertFalse(switch.property("checked"))
        self.assertEqual(ran, [])
        cancel.trigger(None)
        for _ in range(50):
            self.app.processEvents()
            if not dialog.property("visible"):
                break
            time.sleep(0.01)
        self.assertFalse(dialog.property("visible"))
        self.assertEqual(ran, [])
        switch.setProperty("checked", True)
        switch.toggled.emit()
        for _ in range(5):
            self.app.processEvents()
        confirm.trigger(None)
        wait_free()
        for _ in range(50):
            self.app.processEvents()
            if not dialog.property("visible"):
                break
            time.sleep(0.01)
        self.assertFalse(dialog.property("visible"))
        self.assertEqual(ran, [("python3", fis.HANDSRATE, "on", "--now")])

        self.assertEqual(enabled(False, "off", fis.handsrate.HIGH), (True, True))
        switch = window.findChild(QObject, "handsRateSwitch")
        off = window.findChild(QObject, "handsRateOffDialog")
        self.assertIn("up to 1 minute", off.property("subtitle"))

        def toggle_off():
            switch.setProperty("checked", False)
            switch.toggled.emit()
            for _ in range(5):
                self.app.processEvents()
            self.assertTrue(off.property("visible"))
            self.assertTrue(switch.property("checked"))   # (still on until confirmed)
        toggle_off()
        window.findChild(QObject, "handsRateOffCancelAction").trigger(None)
        for _ in range(50):
            self.app.processEvents()
            if not off.property("visible"):
                break
            time.sleep(0.01)
        self.assertFalse(off.property("visible"))
        self.assertEqual(ran, [("python3", fis.HANDSRATE, "on", "--now")])
        toggle_off()
        window.findChild(QObject, "handsRateOffAction").trigger(None)
        wait_free()
        self.assertEqual(ran, [("python3", fis.HANDSRATE, "on", "--now"),
                               ("python3", fis.HANDSRATE, "off", "--now")])
        # the slider sits under "Lazy susan brings screens to you", the switches all there round it
        keys = [e["key"] for e in self.b.handInteractions]
        self.assertEqual(len(keys), len(fis.HAND_INTERACTIONS))
        self.assertIn("SCREEN_SPIN_BRING", keys)


if __name__ == "__main__":
    unittest.main()
