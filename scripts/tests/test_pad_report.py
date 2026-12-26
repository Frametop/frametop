#!/usr/bin/env python3
"""scripts/padreport.py: the pads' reports, presses matched with Steam's, and a game's stalls.
Then scripts/pad-report.py's evdev reader on a pipe. No pad, no Steam.

  scripts/tests/test_pad_report.py
"""
import importlib.util
import os
import sys
import unittest

SCRIPTS = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, SCRIPTS)
import padreport as pr  # noqa: E402

_spec = importlib.util.spec_from_file_location("pad_report", os.path.join(SCRIPTS, "pad-report.py"))
pad_report = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(pad_report)


def presses(*items):
    return [pr.Press(name, at, up) for name, at, up in items]


class Reports(unittest.TestCase):
    def test_a_dualsense_over_bluetooth_and_usb(self):
        body = bytes([128, 128, 128, 128, 0, 200, 7, 0x20 | 1, 0x02, 0, 0])
        want = frozenset({"a", "up", "right", "r1", "r2"})
        self.assertEqual(pr.dualsense(b"\x31\x10" + body), want)
        self.assertEqual(pr.dualsense(b"\x01" + body), want)
        rest = bytes([128, 128, 128, 128, 0, 0, 8, 0x08, 0, 0, 0])
        self.assertEqual(pr.dualsense(b"\x31\x20" + rest), frozenset())
        self.assertIsNone(pr.dualsense(b"\x31\x20"))
        self.assertIsNone(pr.dualsense(b"\x05" + body))

    def test_a_steam_controller(self):
        self.assertEqual(pr.steam_controller({"a", "dpad_left", "l4", "steam"}), {"a", "left"})

    def test_an_evdev_pad(self):
        pad = pr.Evdev({0x02: 255})
        pad.feed(1, 0x130, 1)
        pad.feed(3, 0x10, -1)
        self.assertEqual(pad.feed(3, 0x02, 100), {"a", "left", "l2"})
        pad.feed(3, 0x10, 1)
        self.assertEqual(pad.feed(3, 0x02, 10), {"a", "right"})
        self.assertEqual(pad.feed(1, 0x130, 0), {"right"})

    def test_a_pad_with_its_right_stick_on_the_trigger_axes(self):
        pad = pr.Evdev({0x02: 255, 0x05: 255, 0x09: 255, 0x0A: 255})
        self.assertEqual(pad.feed(3, 0x02, 128), frozenset())
        pad.feed(3, 0x05, 255)
        self.assertEqual(pad.feed(3, 0x0A, 255), {"l2"})
        self.assertEqual(pad.feed(3, 0x09, 255), {"l2", "r2"})


class Matching(unittest.TestCase):
    def test_states_make_presses(self):
        p = pr.Presses()
        for down, at in (({"a"}, 1), ({"a", "b"}, 1.5), ({"b"}, 2), (set(), 3), ({"a"}, 4)):
            p.feed(down, at)
        self.assertEqual(p.end(5), presses(("a", 1, 2), ("b", 1.5, 3), ("a", 4, 5)))

    def test_a_lost_press_isnt_the_next_ones(self):
        pad = presses(("a", 1, 1.1), ("a", 2, 2.1), ("b", 2, 2.1))
        steam = presses(("a", 2.01, 2.11), ("b", 2.01, 2.11), ("x", 3, 3.1))
        m = pr.match(pad, steam)
        self.assertEqual(m.lost, pad[:1])
        self.assertEqual(m.extra, steam[2:])
        self.assertEqual(len(m.pairs), 2)

    def test_two_quick_presses_are_two(self):
        pad = presses(("a", 1, 1.05), ("a", 1.1, 1.15))
        self.assertEqual(pr.match(pad, presses(("a", 1.01, 1.06), ("a", 1.11, 1.16))).lost, [])
        self.assertEqual(len(pr.match(pad, presses(("a", 1.01, 1.16))).lost), 1)

    def test_a_press_inside_a_stall_is_swallowed(self):
        work = [1 + n / 60 for n in range(60)] + [2.2 + n / 60 for n in range(60)]
        gaps = pr.stalls(work)
        self.assertEqual(len(gaps), 1)
        steam = presses(("a", 2.05, 2.12), ("b", 2.05, 2.4), ("x", 1.5, 1.52))
        self.assertEqual(pr.swallowed(steam, gaps), steam[:1])

    def test_the_summary_says_both(self):
        text = "\n".join(pr.summary(presses(("a", 1, 1.1), ("b", 2, 2.1)), presses(("a", 1.01, 1.1)), [1, 1.02, 1.5], 1, 3))
        self.assertIn("never passed on by Steam: 1\n  b at 1.00 s, held 100 ms", text)
        self.assertIn("stalls of 50 ms or more: 1", text)
        self.assertIn("none seen", "\n".join(pr.summary([], [], [], 0, 1)))


class Reading(unittest.TestCase):
    def test_a_press_and_release_in_one_read_are_both_seen(self):
        r, w = os.pipe()
        self.addCleanup(os.close, r)
        ev = pad_report.ft_evdev.EVENT
        with os.fdopen(w, "wb") as f:
            for value in (1, 0):
                f.write(ev.pack(0, 0, 1, 0x130, value) + ev.pack(0, 0, 0, 0, 0))
        pad = pad_report.EvdevPad.__new__(pad_report.EvdevPad)
        pad.fd, pad.pad, pad.reports = r, pr.Evdev(), 0
        self.assertEqual(pad.states(), [{"a"}, frozenset()])


if __name__ == "__main__":
    unittest.main()
