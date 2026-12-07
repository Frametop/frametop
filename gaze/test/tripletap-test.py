#!/usr/bin/env python3
"""Offline test of gaze/tripletap.py: three quick presses of the headset button close the gaze service's
panel. TripleTap's counting, and Watcher end to end through recorder/button.py's real ButtonReader,
reading input_event structs from a FIFO instead of the headset's gpio-keys device. Nothing reads the
real button.

  gaze/test/tripletap-test.py
"""
import os
import sys
import tempfile
import time
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import tripletap  # noqa: E402
from recorder.button import EV_KEY, INPUT_EVENT, KEY_SELECT  # noqa: E402


class Count(unittest.TestCase):
    def test_three_quick(self):
        t = tripletap.TripleTap()
        self.assertEqual([t.press(x) for x in (10.0, 10.3, 10.6)], [False, False, True])

    def test_a_slow_press_starts_over(self):
        t = tripletap.TripleTap()
        self.assertEqual([t.press(x) for x in (1.0, 1.3, 2.0, 2.4, 2.8)], [False, False, False, False, True])

    def test_a_fourth_starts_a_new_count(self):
        t = tripletap.TripleTap()
        self.assertEqual([t.press(x) for x in (0, 0.2, 0.4, 0.6, 0.8)], [False, False, True, False, False])

    def test_one_or_two_presses_dont(self):
        t = tripletap.TripleTap()
        self.assertEqual([t.press(x) for x in (0, 0.2, 5, 5.2)], [False] * 4)


class Watch(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="ft-tripletap-test-")
        self.fifo = os.path.join(self.dir, "button")
        os.mkfifo(self.fifo)
        self.logs = []
        self.w = tripletap.Watcher(self.logs.append, find=lambda: self.fifo)

    def tearDown(self):
        self.w.stop()

    def presses(self, n, gap):
        fd = os.open(self.fifo, os.O_WRONLY)   # (blocks until the reader has it open)
        try:
            for _ in range(n):
                for value in (1, 0):
                    now = time.time()
                    os.write(fd, INPUT_EVENT.pack(int(now), int(now % 1 * 1e6), EV_KEY, KEY_SELECT, value))
                    time.sleep(0.05)
                time.sleep(gap)
        finally:
            os.close(fd)

    def fired_within(self, seconds):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            if self.w.fired():
                return True
            time.sleep(0.02)
        return False

    def test_three_quick_presses_fire_once(self):
        self.w.start()
        self.presses(3, 0.1)
        self.assertTrue(self.fired_within(2))
        self.assertFalse(self.w.fired())

    def test_slow_presses_dont(self):
        self.w.start()
        self.presses(3, tripletap.TAP_GAP_S + 0.2)
        self.assertFalse(self.fired_within(0.5))

    def test_stopped_it_reads_nothing(self):
        self.w.start()
        self.w.stop()
        self.assertFalse(self.w.running)
        self.assertFalse(self.w.fired())

    def test_no_button_said_once(self):
        w = tripletap.Watcher(self.logs.append, find=lambda: None)
        w.start()
        w.start()
        self.assertFalse(w.running)
        self.assertEqual(len([s for s in self.logs if "not found" in s]), 1)


if __name__ == "__main__":
    unittest.main()
