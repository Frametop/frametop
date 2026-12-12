"""npu/app/npud/reboot.py, the needs-reboot marker: what it says and how it's written (never through a link), and
a later start's check: it exits while the DSP still needs the reboot, and a DSP that looks sound keeps the marker
until that start's self-test clears it."""
import pathlib
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "app/npud"))
import reboot   # noqa: E402


class Write(unittest.TestCase):
    def test_the_marker_says_why(self):
        with tempfile.TemporaryDirectory() as d:
            marker, logs = pathlib.Path(d) / reboot.NEEDS_REBOOT, []
            reboot.write(marker, "stock completion window expired after DSP completion", logs.append)
            text = marker.read_text()
            self.assertTrue(text.endswith(" stock completion window expired after DSP completion\n"), text)
            self.assertEqual(marker.stat().st_mode & 0o777, 0o644)
            self.assertIn("the DSP needs a reboot", logs[-1])

    def test_a_marker_it_cannot_write_is_logged(self):
        logs = []
        reboot.write(pathlib.Path("/nonexistent/dir") / reboot.NEEDS_REBOOT, "why", logs.append)
        self.assertTrue(logs[0].startswith("could not write"))

    def test_it_never_writes_through_a_link(self):
        with tempfile.TemporaryDirectory() as d:
            target, marker = pathlib.Path(d) / "target", pathlib.Path(d) / reboot.NEEDS_REBOOT
            target.write_text("keep")
            marker.symlink_to(target)
            reboot.write(marker, "why", lambda m: None)
            self.assertEqual(target.read_text(), "keep")


class Recheck(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.marker, self.logs = pathlib.Path(self.dir.name) / reboot.NEEDS_REBOOT, []

    def tearDown(self):
        self.dir.cleanup()

    def test_no_marker_no_check(self):
        def unsound():
            raise AssertionError("checked the DSP with no marker")
        self.assertFalse(reboot.recheck(self.marker, unsound, self.logs.append))

    def test_still_unsound_exits(self):
        reboot.write(self.marker, "why", lambda m: None)
        with self.assertRaises(SystemExit) as e:
            reboot.recheck(self.marker, lambda: "stale callback 0xf0a92000", self.logs.append)
        self.assertEqual(e.exception.code, 1)
        self.assertTrue(self.marker.exists())
        self.assertIn("the DSP still needs a reboot (stale callback 0xf0a92000)", self.logs[-1])

    def test_sound_keeps_the_marker_until_the_self_test(self):
        reboot.write(self.marker, "why", lambda m: None)
        self.assertTrue(reboot.recheck(self.marker, lambda: None, self.logs.append))
        self.assertTrue(self.marker.exists())      # a self-test that fails leaves it saying so
        reboot.clear(self.marker, self.logs.append)
        self.assertFalse(self.marker.exists())
        self.assertEqual(self.logs[-1], "the DSP is sound again")


if __name__ == "__main__":
    unittest.main()
