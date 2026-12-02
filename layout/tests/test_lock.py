"""ft-layout's one-at-a-time lock (take_lock): most commands give way to one already running, and
`scale` waits for it, so KWin's outputs still get laid out after ft-screens asked."""
import fcntl
import os
import sys
import tempfile
import threading
import time
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(__file__), ".."))
import ft_layout as L  # noqa: E402


class Lock(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.path = os.path.join(self.tmp.name, "lock")

    def tearDown(self):
        self.tmp.cleanup()

    def test_free(self):
        with open(self.path, "w") as lock:
            self.assertTrue(L.take_lock(lock))

    def test_held_gives_way_at_once(self):
        with open(self.path, "w") as other, open(self.path, "w") as lock:
            fcntl.flock(other, fcntl.LOCK_EX)
            started = time.monotonic()
            self.assertFalse(L.take_lock(lock))
            self.assertLess(time.monotonic() - started, 0.2)

    def test_waits_for_the_other_to_finish(self):
        with open(self.path, "w") as other, open(self.path, "w") as lock:
            fcntl.flock(other, fcntl.LOCK_EX)
            threading.Timer(0.3, lambda: fcntl.flock(other, fcntl.LOCK_UN)).start()
            self.assertTrue(L.take_lock(lock, wait=5))

    def test_gives_up_after_the_wait(self):
        with open(self.path, "w") as other, open(self.path, "w") as lock:
            fcntl.flock(other, fcntl.LOCK_EX)
            self.assertFalse(L.take_lock(lock, wait=0.3))


if __name__ == "__main__":
    unittest.main()
