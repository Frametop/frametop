#!/usr/bin/env python3
"""Tests for hands/handsinput.py, the hand tracking install's step that turns hand input on: an
untouched config gets all three hand inputs, a choice made in Frametop Settings is left alone at
every later install, and the rest of the file is kept. In a temporary frametop.conf, with no relay.

  python3 hands/tests/test_handsinput.py
"""
import os
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.dirname(HERE))
import handsinput as hi  # noqa: E402
import handsmode as hm  # noqa: E402

SHIPPED = os.path.join(ROOT, "session", "frametop.conf.example")
ALL_ON = {"gaze_clicks": True, "ray": True, "touch": True}
ALL_OFF = {"gaze_clicks": False, "ray": False, "touch": False}


class DefaultTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.path = os.path.join(tmp.name, "frametop.conf")
        self.told = 0

    def write(self, text):
        with open(self.path, "w", encoding="utf-8") as f:
            f.write(text)

    def read(self):
        with open(self.path, encoding="utf-8") as f:
            return f.read()

    def default(self):
        def tell():
            self.told += 1
        return hi.default(self.path, tell)

    def methods(self):
        return hm.methods_of(hm.read_conf(self.path))

    def choose(self, method, on):
        """As Frametop Settings' Hands page switches one hand input."""
        for key, value in hm.method_writes(hm.read_conf(self.path), method, on).items():
            hm.write_value(key, value, self.path)

    def unchanged(self):
        before = self.read()
        self.default()
        self.assertEqual(self.read(), before)
        self.assertEqual(self.told, 0)

    def test_the_example_config(self):
        with open(SHIPPED, encoding="utf-8") as f:
            shipped = f.read()
        self.assertEqual(shipped.split("\n").count(hi.EXAMPLE), 1, "EXAMPLE is the example config's line")
        self.write(shipped)
        self.assertEqual(self.methods(), ALL_OFF, "off without hand tracking")
        self.assertIn("on (the default", self.default())
        self.assertEqual(self.methods(), ALL_ON)
        self.assertEqual(self.told, 1, "the relay rereads it")
        kept = [line for line in shipped.split("\n") if line != hi.EXAMPLE]
        self.assertEqual([line for line in self.read().split("\n") if not line.startswith("POINTER_HANDS=")], kept)

    def test_no_line_or_no_file(self):
        self.default()
        self.assertEqual(self.methods(), ALL_ON, "no file")
        self.write("POINTER_GAZE=1\n")
        self.default()
        self.assertEqual(self.methods(), ALL_ON)
        self.assertIn("POINTER_GAZE=1\n", self.read())

    def test_a_comment_isnt_a_choice(self):
        self.write("# POINTER_HANDS=0 here\n#POINTER_HANDS=0\n" + hi.EXAMPLE + "\n")
        self.default()
        self.assertEqual(self.methods(), ALL_ON)

    def test_once_on_it_stays(self):
        self.write(hi.EXAMPLE + "\n")
        self.default()
        self.told = 0
        self.unchanged()

    def test_switched_off_in_settings_stays_off(self):
        self.write(hi.EXAMPLE + "\n")
        self.default()
        for method in hm.METHODS:
            self.choose(method, False)
        self.told = 0
        self.unchanged()
        self.assertEqual(self.methods(), ALL_OFF)

    def test_tried_and_switched_off_before_this_default(self):
        self.write(hi.EXAMPLE + "\nHANDS_NEAR=1\n")
        self.choose("ray", True)
        self.choose("ray", False)
        self.unchanged()
        self.assertEqual(self.methods(), ALL_OFF)

    def test_an_input_switched_off_stays_off(self):
        self.write(hi.EXAMPLE + "\nHANDS_NEAR=0\nPOINTER_GAZE_PINCH=0\n")
        self.default()
        self.assertEqual(self.methods(), {"gaze_clicks": False, "ray": True, "touch": False})

    def test_one_input_picked_on_its_own(self):
        for method in hm.METHODS:
            self.write(hi.EXAMPLE + "\nHANDS_NEAR=1\n")
            self.choose(method, True)
            self.unchanged()
            self.assertEqual(self.methods(), {m: m == method for m in hm.METHODS})

    def test_an_edit_by_hand(self):
        for line in ("POINTER_HANDS=0", "POINTER_HANDS=0   # 1 = pinches click", "POINTER_HANDS=0 # no"):
            self.write(line + "\n")
            self.unchanged()

    def test_the_last_line_counts(self):
        self.write(hi.EXAMPLE + "\nPOINTER_HANDS=0\n")
        self.unchanged()

    def test_the_relay_not_running(self):
        hi.RELAY, was = "\0frametop_relay_test_nobody", hi.RELAY
        self.addCleanup(setattr, hi, "RELAY", was)
        hi.tell_relay()


class InstallTest(unittest.TestCase):
    def test_the_hand_tracking_install_runs_it(self):
        with open(os.path.join(ROOT, "hands", "run.sh"), encoding="utf-8") as f:
            install = f.read().split("\n  install)\n", 1)[1].split("\n  caps)", 1)[0]
        self.assertRegex(install, r'hands/handsinput\.py"\) default \|\|')

    def test_usage(self):
        self.assertEqual(hi.main([]), 2)


if __name__ == "__main__":
    unittest.main()
