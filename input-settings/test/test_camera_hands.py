"""Frametop Settings' real-hand passthrough (camera_hands.py) and camera row (camera_sync.py): the
switch's writes and what ft-handview and ft-screens are told, the sliders kept in range, and the
row's text and resync, with made-up settings, hosts and logs. Needs PySide6 (the image's python3).
Run: python3 input-settings/test/test_camera_hands.py"""
import os
import sys
import threading
import time
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "input-settings"))
sys.path.insert(0, str(ROOT / "avatar"))
import camera_hands as ch  # noqa: E402
import camera_sync as cs  # noqa: E402
import hand_models  # noqa: E402
from PySide6.QtCore import QCoreApplication  # noqa: E402


class Settings(unittest.TestCase):
    def test_default_model_is_the_hand_models_one(self):
        self.assertEqual(ch.DEFAULT_MODEL, hand_models.DEFAULT)
        self.assertIn(ch.MODEL, hand_models.TITLES)

    def test_on_remembers_the_drawn_model_and_off_goes_back(self):
        self.assertTrue(ch.is_on({}))                                   # on by default
        self.assertEqual(ch.switch({}, True), ({}, "camera"))
        self.assertEqual(ch.switch({}, False), ({"HANDS_VIEW_MODEL": "ultraleap"}, "ultraleap"))
        conf = {"HANDS_VIEW_MODEL": "robot"}
        writes, model = ch.switch(conf, True)
        self.assertEqual((writes["HANDS_VIEW_MODEL_DRAWN"], model), ("robot", "camera"))
        conf.update(writes)
        self.assertTrue(ch.is_on(conf))
        self.assertEqual(ch.switch(conf, True), ({}, "camera"))          # on again: nothing to write
        self.assertEqual(ch.switch(conf, False), ({"HANDS_VIEW_MODEL": "robot"}, "robot"))

    def test_off_with_nothing_remembered_is_the_default(self):
        self.assertEqual(ch.switch({"HANDS_VIEW_MODEL": "camera"}, False)[1], "ultraleap")
        self.assertEqual(ch.switch({"HANDS_VIEW_MODEL": "camera", "HANDS_VIEW_MODEL_DRAWN": "camera"}, False)[1], "ultraleap")
        self.assertEqual(ch.switch({"HANDS_VIEW_MODEL": "robot"}, False), ({}, "robot"))

    def test_cutouts_still_on_go_off_either_way(self):
        for on in (True, False):
            self.assertEqual(ch.switch({"HANDS_CUTOUTS": "1"}, on)[0]["HANDS_CUTOUTS"], "0")
        self.assertNotIn("HANDS_CUTOUTS", ch.switch({"HANDS_CUTOUTS": "0"}, True)[0])

    def test_look_defaults_range_and_junk(self):
        self.assertEqual(ch.look({}), {"margin": 1.5, "grow": 5.0, "soft": 6.0, "bright": 0.44})
        got = ch.look({"HANDS_VIEW_CAMERA_GROW": "40", "HANDS_VIEW_CAMERA_SOFT": "thin", "HANDS_VIEW_CAMERA_BRIGHT": "0.1"})
        self.assertEqual(got, {"margin": 1.5, "grow": 12.0, "soft": 6.0, "bright": 0.3})


class Object(unittest.TestCase):
    def setUp(self):
        self.conf, self.view, self.screens = {"OTHER": "1"}, [], []
        self.hands = ch.CameraHands(lambda: dict(self.conf), self.conf.__setitem__, self.view.append, self.screens.append)
        self.changes = []
        self.hands.changed.connect(lambda: self.changes.append(1))

    def test_switch_writes_and_tells_ft_handview(self):
        self.conf["HANDS_VIEW_MODEL"] = "godot"
        self.hands.setOn(True)
        self.assertEqual((self.conf["HANDS_VIEW_MODEL"], self.view, self.screens), ("camera", ["model camera"], []))
        self.assertTrue(self.hands.on)
        self.hands.setOn(False)
        self.assertEqual((self.conf["HANDS_VIEW_MODEL"], self.view[-1]), ("godot", "model godot"))
        self.assertEqual((self.conf["OTHER"], len(self.changes)), ("1", 2))

    def test_switch_turns_the_cutouts_off_in_ft_screens(self):
        self.conf["HANDS_CUTOUTS"] = "1"
        self.assertTrue(self.hands.cutoutsOn)
        self.hands.setOn(True)
        self.assertEqual((self.conf["HANDS_CUTOUTS"], self.screens), ("0", ["cutouts off"]))
        self.assertFalse(self.hands.cutoutsOn)

    def test_camera_fit_is_separate_from_tracking(self):
        self.hands.setGuide(False)
        self.hands.fit()
        self.hands.skipFit()
        self.assertFalse(self.hands.guide)
        self.assertEqual(self.view, ["camera guide off", "camera fit start", "camera fit skip"])
        self.assertNotIn("HANDS_PROFILE", self.conf)

    def test_profile_preserves_separate_edges(self):
        self.assertTrue(self.hands.tight)
        self.hands.setLook("grow", 4.5)
        self.hands.setTight(False)
        self.assertFalse(self.hands.tight)
        self.hands.setLook("margin", 9)
        self.assertEqual(self.view[-2:], ["camera tight off", "camera margin 5"])
        self.hands.setTight(True)
        self.assertEqual(self.view[-1], "camera tight on")
        self.assertEqual(self.hands.look["grow"], 4.5)
        self.assertEqual(self.hands.look["margin"], 5)
        self.assertNotIn("HANDS_PROFILE", self.conf)

    def test_forearm_switch(self):
        self.assertTrue(self.hands.arm)
        self.hands.setArm(False)
        self.assertFalse(self.hands.arm)
        self.assertEqual(self.view[-1], "camera arm off")

    def test_colour_switch_writes_and_tells_ft_handview(self):
        self.assertTrue(self.hands.colour)   # colour where there's a module, unless switched off
        self.hands.setColour(True)
        self.assertEqual((self.conf["HANDS_VIEW_COLOR"], self.view[-1]), ("1", "camera colour on"))
        self.assertTrue(self.hands.colour)
        self.hands.setColour(False)
        self.assertEqual((self.conf["HANDS_VIEW_COLOR"], self.view[-1]), ("0", "camera colour off"))
        self.assertFalse(self.hands.colour)

    def test_night_vision_changes_availability_only(self):
        ring = {"alive": True, "colour": ["left", "right"]}
        hands = ch.CameraHands(lambda: dict(self.conf), self.conf.__setitem__, self.view.append, self.screens.append,
                               read_ring=lambda: ring)
        hands.refresh()
        self.assertIn("Colour cameras available", hands.colourNote)
        # Camera Control stops the colour cameras with Room View off: the note says colour needs it
        self.assertIn("while Room View is on", hands.colourNote)
        ring["alive"] = False
        hands.refresh()
        self.assertIn("Waiting", hands.colourNote)
        ring.update(alive=True, colour=[])
        hands.refresh()
        self.assertTrue(hands.colour)
        self.assertIn("automatically", hands.colourNote)
        self.assertEqual((self.view, self.screens, self.conf), ([], [], {"OTHER": "1"}))
        ring["colour"] = ["left"]
        hands.refresh()
        self.assertIn("Colour cameras available", hands.colourNote)
        hands.setColour(False)
        for cameras in ([], ["left", "right"]):
            ring["colour"] = cameras
            hands.refresh()
            self.assertIn("stay black and white", hands.colourNote)
            self.assertFalse(hands.colour)
        self.assertEqual(self.view, ["camera colour off"])
        hands.setColour(True)
        self.assertIn("Colour cameras available", hands.colourNote)
        self.assertEqual((self.view[-1], self.screens), ("camera colour on", []))

    def test_sliders_write_and_send_in_range(self):
        self.hands.setLook("grow", 3.5)
        self.assertEqual((self.conf["HANDS_VIEW_CAMERA_GROW"], self.view[-1]), ("3.5", "camera grow 3.5"))
        self.hands.setLook("soft", 99)
        self.assertEqual(self.view[-1], "camera soft 10")
        self.hands.setLook("bright", 0.8)
        self.assertEqual(self.conf["HANDS_VIEW_CAMERA_BRIGHT"], "0.8")
        self.assertEqual(self.hands.look, {"margin": 1.5, "grow": 3.5, "soft": 10.0, "bright": 0.8})
        n = len(self.view)
        self.hands.setLook("tint", 1)   # not a slider: nothing written or sent
        self.assertEqual(len(self.view), n)
        self.hands.resetLook()
        self.assertEqual(self.hands.look, {"margin": 1.5, "grow": 5.0, "soft": 6.0, "bright": 0.44})
        self.assertEqual(self.hands.ranges["grow"], {"min": 0.0, "max": 12.0, "step": 0.5, "default": 5.0})


class Done:
    def __init__(self, returncode=0, stdout="", stderr=""):
        self.returncode, self.stdout, self.stderr = returncode, stdout, stderr


def wait(done, seconds=5):
    end = time.time() + seconds
    while not done() and time.time() < end:
        time.sleep(0.01)
    return done()


class Row(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QCoreApplication.instance() or QCoreApplication([])

    def test_describe(self):
        self.assertIn("in step", cs.describe({"state": "in"})["text"])
        at = cs.camsync.stamp("Tue Dec 08 2026 13:10:49.000000 INFO: x")[0]
        out = cs.describe({"state": "out", "at": at, "cause_text": "another app took the colour cameras", "camera_control": True})
        self.assertIn("since 13:10:49: another app took the colour cameras", out["text"])
        self.assertIn("Camera Control", out["hint"])
        self.assertEqual(cs.describe({"state": "out", "at": at})["hint"], "")
        self.assertIn("Can't tell: no XRService log", cs.describe({})["text"])
        self.assertIn("starting", cs.describe({"state": "settling"})["text"])

    def test_refresh_reads_off_the_ui_thread(self):
        where = []
        row = cs.CameraSync(None, None, status=lambda: where.append(threading.current_thread()) or {"state": "in"})
        row.refresh()
        self.assertTrue(wait(lambda: row.view["state"] == "in"))
        self.assertIsNot(where[0], threading.main_thread())
        broken = cs.CameraSync(None, None, status=lambda: (_ for _ in ()).throw(OSError("no log")))
        broken.refresh()
        self.assertTrue(wait(lambda: "no log" in broken.view["text"]))

    def test_resync_runs_the_watcher_on_the_host_once_at_a_time(self):
        ran, said, gate = [], [], threading.Event()

        def host(*cmd, timeout=20):
            ran.append((cmd, timeout))
            gate.wait(5)
            return Done(0, "13:52:37 resync: The upper cameras are in step with the side ones again.\n")

        row = cs.CameraSync(host, lambda text, bad: said.append((text, bad)), status=lambda: {"state": "in"})
        old, cs.COOLDOWN = cs.COOLDOWN, 0.0
        try:
            row.resync()
            self.assertTrue(row.busy)
            row.resync()   # held: not run twice
            gate.set()
            self.assertTrue(wait(lambda: not row.busy))
        finally:
            cs.COOLDOWN = old
        self.assertEqual(len(ran), 1)
        self.assertEqual(ran[0][0][1:], (cs.CAMWATCH, "--resync", "--worn-ok"))
        self.assertTrue(os.path.exists(cs.CAMWATCH))
        self.assertGreaterEqual(ran[0][1], 100)
        self.assertEqual(said, [("The upper cameras are in step with the side ones again.", False)])
        self.assertEqual(row.view["state"], "in")

    def test_a_resync_that_fails_says_so_and_frees_the_button(self):
        said = []
        row = cs.CameraSync(lambda *cmd, timeout=20: Done(1, "", "no host"), lambda text, bad: said.append((text, bad)),
                            status=lambda: {"state": "out"})
        old, cs.COOLDOWN = cs.COOLDOWN, 0.0
        try:
            row.resync()
            self.assertTrue(wait(lambda: not row.busy and said))
        finally:
            cs.COOLDOWN = old
        self.assertEqual(said, [("no host", True)])


if __name__ == "__main__":
    unittest.main()
