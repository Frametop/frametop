#!/usr/bin/env python3
"""session/plasmawatch.py: when ft-plasmawatch notes a stalled plasmashell or KWin, starts
plasmashell again, and leaves it be.

  python3 session/tests/test_plasmawatch.py
"""
import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.realpath(__file__)), ".."))
import plasmawatch  # noqa: E402


def kinds(acts):
    return [a[0] for a in acts]


class StallTest(unittest.TestCase):
    def test_answers_do_nothing(self):
        s = plasmawatch.Stall("plasmashell")
        self.assertEqual(s.answered(0), [])
        self.assertEqual(s.answered(5), [])

    def test_a_stall_is_noted_then_restarted_after_a_minute(self):
        s = plasmawatch.Stall("plasmashell")
        self.assertEqual(kinds(s.missed(0)), ["note", "snapshot"])
        self.assertEqual(s.missed(10), [])
        self.assertEqual(kinds(s.missed(20)), ["note", "snapshot"])
        self.assertNotIn("restart", kinds(s.missed(55)))
        self.assertIn("restart", kinds(s.missed(60)))
        self.assertNotIn("restart", kinds(s.missed(65)), "not again straight away")
        back = s.answered(70)
        self.assertEqual(kinds(back), ["note"])
        self.assertIn("70 s", back[0][1])

    def test_kwin_is_only_watched(self):
        s = plasmawatch.Stall("KWin", can_restart=False)
        acts = []
        for t in range(0, 300, 5):
            acts += s.missed(t)
        self.assertNotIn("restart", kinds(acts))
        self.assertIn("snapshot", kinds(acts))

    def test_restarts_are_capped(self):
        s = plasmawatch.Stall("plasmashell", max_restarts=3, window=600)
        restarts = 0
        notes = []
        for t in range(0, 590, 5):
            for a in s.missed(t):
                restarts += a[0] == "restart"
                notes.append(a[1] if a[0] == "note" else "")
        self.assertEqual(restarts, 3)
        self.assertEqual(sum("leaving it" in n for n in notes), 1, "said once")
        # ten minutes on, it may try again
        s.answered(700)
        acts = []
        for t in range(700, 780, 5):
            acts += s.missed(t)
        self.assertIn("restart", kinds(acts))

    def test_gone_is_not_a_stall(self):
        s = plasmawatch.Stall("plasmashell")
        s.missed(0)
        self.assertEqual(s.gone(30), [])
        self.assertEqual(kinds(s.missed(40)), ["note", "snapshot"], "a new stall starts from here")
        self.assertNotIn("restart", kinds(s.missed(90)))


class ThreadsLineTest(unittest.TestCase):
    def test_main_first_and_busy_ones(self):
        before = {10: ("plasmashell", "S", "futex_wait_queue", 100), 11: ("QDBusConnection", "S", "do_poll", 5),
                  12: ("gallium", "S", "futex_wait_queue", 0)}
        after = {10: ("plasmashell", "S", "futex_wait_queue", 100), 11: ("QDBusConnection", "S", "do_poll", 5),
                 12: ("gallium", "R", "", 200)}
        line = plasmawatch.threads_line(before, after, 2.0, ticks=100)
        self.assertTrue(line.startswith("main 10 plasmashell: S futex_wait_queue 0% cpu"), line)
        self.assertIn("12 gallium: R - 100% cpu", line)
        self.assertNotIn("QDBusConnection", line)

    def test_first_reading_and_gone(self):
        line = plasmawatch.threads_line({}, {7: ("kwin_wayland", "D", "msm_wait", 3)}, 0)
        self.assertEqual(line, "main 7 kwin_wayland: D msm_wait")
        self.assertEqual(plasmawatch.threads_line({}, {}, 1), "no threads (gone)")


if __name__ == "__main__":
    unittest.main()
