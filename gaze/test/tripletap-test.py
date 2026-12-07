#!/usr/bin/env python3
"""Offline test of gaze/tripletap.py: on the gaze service's panel one press of the headset button clicks
and three quick presses close it. Taps' counting, and Watcher end to end through recorder/button.py's
real ButtonReader,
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


def run(times, end):
    """Taps fed times, asked due() every 0.05 s up to end: what came out, in order."""
    t, out, now = tripletap.Taps(), [], 0.0
    times = list(times)
    while now <= end:
        while times and times[0] <= now:
            t.press(times.pop(0))
        g = t.due(now)
        while g:
            out.append(g)
            g = t.due(now)
        now = round(now + 0.05, 2)
    return out


class Count(unittest.TestCase):
    def test_three_quick_close(self):
        self.assertEqual(run((10.0, 10.3, 10.6), 12), ["close"])

    def test_one_press_clicks_once_the_gap_passes(self):
        t = tripletap.Taps()
        t.press(1.0)
        self.assertIsNone(t.due(1.0 + tripletap.TAP_GAP_S - 0.05))
        self.assertEqual(t.due(1.0 + tripletap.TAP_GAP_S + 0.05), "click")
        self.assertIsNone(t.due(5))

    def test_slow_presses_each_click(self):
        self.assertEqual(run((1.0, 2.0, 3.0), 5), ["click", "click", "click"])

    def test_two_quick_then_none_is_nothing(self):
        self.assertEqual(run((0, 0.2), 3), [])

    def test_a_fourth_quick_one_starts_over(self):
        self.assertEqual(run((0, 0.2, 0.4, 0.6), 3), ["close", "click"])

    def test_a_late_press_settles_the_one_before(self):
        t = tripletap.Taps()   # (due() not asked between them: the first still counts as a click)
        t.press(0)
        t.press(2)
        self.assertEqual(t.due(2.1), "click")
        self.assertIsNone(t.due(2.2))
        self.assertEqual(t.due(3), "click")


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

    def gestures_within(self, seconds):
        out, end = [], time.monotonic() + seconds
        while time.monotonic() < end:
            g = self.w.gesture()
            if g:
                out.append(g)
            time.sleep(0.02)
        return out

    def test_three_quick_presses_close_once(self):
        self.w.start()
        self.presses(3, 0.1)
        self.assertEqual(self.gestures_within(1.5), ["close"])

    def test_one_press_clicks(self):
        self.w.start()
        self.presses(1, 0)
        self.assertEqual(self.gestures_within(1.5), ["click"])

    def test_slow_presses_click_each(self):
        self.w.start()
        self.presses(2, tripletap.TAP_GAP_S + 0.2)
        self.assertEqual(self.gestures_within(1.5), ["click", "click"])

    def test_stopped_it_reads_nothing(self):
        self.w.start()
        self.w.stop()
        self.assertFalse(self.w.running)
        self.assertIsNone(self.w.gesture())

    def test_a_reader_still_stopping_doesnt_count_twice(self):
        # stop() doesn't wait for its reader's thread: a press it sees after a start() goes to its own Taps
        made = []

        class Reader:
            def __init__(self, path, on_gesture, log=None, on_down=None):
                self.on_down = on_down
                made.append(self)

            def start(self):
                return self

            def stop(self, wait=True):
                pass
        w = tripletap.Watcher(self.logs.append, find=lambda: "button", reader=Reader, clock=lambda: 10.0)
        w.start()
        w.stop()
        w.start()
        for r in made:
            r.on_down(9.0)   # one press, seen by both readers
        self.assertEqual(w.gesture(), "click")

    def test_no_button_said_once(self):
        w = tripletap.Watcher(self.logs.append, find=lambda: None)
        w.start()
        w.start()
        self.assertFalse(w.running)
        self.assertEqual(len([s for s in self.logs if "not found" in s]), 1)


if __name__ == "__main__":
    unittest.main()
