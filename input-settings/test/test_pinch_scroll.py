"""The Hands page's Invert pinch scroll switch (input-settings/pinch_scroll.py): its state from
frametop.conf, and what it writes, keeping a speed set by hand and one that's off.
Run: python3 input-settings/test/test_pinch_scroll.py"""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import pinch_scroll  # noqa: E402

RAY, GAZE = pinch_scroll.KEYS


class PinchScroll(unittest.TestCase):
    def test_default_is_natural_and_on_flips_both(self):
        self.assertFalse(pinch_scroll.inverted({}))
        self.assertEqual(pinch_scroll.writes({}, True), {RAY: "-1", GAZE: "-1"})
        self.assertEqual(pinch_scroll.writes({}, False), {})
        self.assertTrue(pinch_scroll.inverted({RAY: "-1", GAZE: "-1"}))
        self.assertEqual(pinch_scroll.writes({RAY: "-1", GAZE: "-1"}, False), {RAY: "1", GAZE: "1"})

    def test_keeps_a_speed_and_an_off(self):
        self.assertEqual(pinch_scroll.writes({RAY: "2.5", GAZE: "0"}, True), {RAY: "-2.5"})
        self.assertTrue(pinch_scroll.inverted({RAY: "0", GAZE: "-1"}))   # (the ray's off: gaze says)
        self.assertFalse(pinch_scroll.inverted({RAY: "0", GAZE: "0"}))
        self.assertEqual(pinch_scroll.writes({RAY: "0", GAZE: "0"}, True), {})

    def test_one_already_round_is_left(self):
        self.assertEqual(pinch_scroll.writes({RAY: "-1"}, True), {GAZE: "-1"})
        self.assertEqual(pinch_scroll.writes({RAY: "junk", GAZE: " "}, True), {RAY: "-1", GAZE: "-1"})


if __name__ == "__main__":
    unittest.main()
