"""npu/app/npud/realtime.py: the serving loop's real-time priority, SCHED_FIFO under SteamVR's tracking threads;
NPUD_RT_PRIORITY picks 1 to 19 or 0 for off, anything else is logged and the default taken."""
import os
import pathlib
import sys
import unittest
from unittest import mock

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "app/npud"))
import realtime as R   # noqa: E402


class RealTime(unittest.TestCase):
    def setUp(self):
        self.set = []
        patch = mock.patch.object(os, "sched_setscheduler",
                                  lambda pid, policy, param: self.set.append((pid, policy, param.sched_priority)))
        patch.start()
        self.addCleanup(patch.stop)

    def test_fifo_under_steamvrs_tracking_threads(self):
        logs = []
        R.real_time(logs.append, "")
        self.assertEqual([(p, prio) for p, _, prio in self.set], [(0, R.RT_PRIORITY)])
        self.assertTrue(self.set[0][1] & os.SCHED_FIFO == os.SCHED_FIFO)
        self.assertLess(R.RT_PRIORITY, 20)
        self.assertEqual(logs, ["real-time priority: FIFO %d" % R.RT_PRIORITY])

    def test_one_it_may_take(self):
        R.real_time(lambda m: None, "5")
        self.assertEqual([prio for _, _, prio in self.set], [5])

    def test_zero_leaves_it_ordinary(self):
        logs = []
        R.real_time(logs.append, "0")
        self.assertEqual((self.set, logs), ([], ["real-time priority: off"]))

    def test_anything_else_is_logged_and_the_default_taken(self):
        for raw in ("20", "99", "-1", "off"):
            logs = []
            R.real_time(logs.append, raw)
            self.assertTrue(logs[0].startswith("NPUD_RT_PRIORITY=%s: " % raw), logs)
        self.assertEqual([prio for _, _, prio in self.set], [R.RT_PRIORITY] * 4)

    def test_a_refusal_is_logged_not_raised(self):
        def refuse(*a):
            raise PermissionError(1, "Operation not permitted")
        logs = []
        with mock.patch.object(os, "sched_setscheduler", refuse):
            R.real_time(logs.append, "5")
        self.assertTrue(logs[0].startswith("real-time priority: not set"))


if __name__ == "__main__":
    unittest.main()
