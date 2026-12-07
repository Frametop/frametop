#!/usr/bin/env python3
"""Offline test of the headset button on the gaze service's panel (gaze/gazecheck.py,
Checks.button_tick): one press takes the dot as a left click does (calaccept), three quick presses
close the panel (calquit), and the button is read only while a check is up.

A fake Watcher stands in for gaze/tripletap.py's (gaze/test/tripletap-test.py runs the real one):
nothing reaches the live gaze service, the pointer helper, ft-eyes, or the button. HOME is a temp
folder.

  gaze/test/headset-button-test.py
"""
import os
import tempfile

HOME = tempfile.mkdtemp(prefix="ft-gaze-headset-button-test-")
os.environ["HOME"] = HOME  # before gazecal: its STATE follows HOME

import selectors  # noqa: E402
import shutil  # noqa: E402
import sys  # noqa: E402
import types  # noqa: E402
import unittest  # noqa: E402

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import gazecheck  # noqa: E402

tag = f"ft_gaze_headset_button_test_{os.getpid()}"
gazecheck.PANEL = f"\0{tag}_panel"
gazecheck.POINTER = f"\0{tag}_helper"
gazecheck.EYES = f"\0{tag}_eyes"
logs = []
gazecheck.log = logs.append


class Button:
    """The Watcher's part button_tick uses: gesture() hands out what was queued."""

    def __init__(self):
        self.running, self.queued = False, []

    def start(self):
        self.running = True

    def stop(self):
        self.running = False

    def gesture(self):
        return self.queued.pop(0) if self.queued else None


class Tick(unittest.TestCase):
    def setUp(self):
        svc = types.SimpleNamespace(one_eye=None, weights={})
        self.checks = gazecheck.Checks(svc, selectors.DefaultSelector())
        self.checks.button = self.button = Button()
        self.quits = []
        self.checks.quit = lambda: self.quits.append(True)
        self.checks.check = {"kind": "full", "accept": False, "accept_at": None}

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(HOME, ignore_errors=True)

    def test_a_press_takes_the_dot(self):
        self.button.queued = ["click"]
        self.checks.button_tick()
        self.assertTrue(self.checks.check["accept"])
        self.assertIsNotNone(self.checks.check["accept_at"])
        self.assertEqual(self.quits, [])

    def test_three_close_the_panel(self):
        self.button.queued = ["close"]
        self.checks.button_tick()
        self.assertEqual(self.quits, [True])
        self.assertFalse(self.checks.check["accept"])

    def test_nothing_pressed_nothing_done(self):
        self.checks.button_tick()
        self.assertTrue(self.button.running)
        self.assertFalse(self.checks.check["accept"])
        self.assertEqual(self.quits, [])

    def test_without_a_check_it_isnt_read(self):
        self.checks.button_tick()
        self.checks.check = None
        self.button.queued = ["click"]
        self.checks.button_tick()
        self.assertFalse(self.button.running)
        self.assertEqual(self.button.queued, ["click"])


if __name__ == "__main__":
    unittest.main()
