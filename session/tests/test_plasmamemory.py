"""Offline /proc fixtures for the desktop memory recorder."""
import os
from pathlib import Path
import queue
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

SESSION = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(SESSION))
import plasmamemory as memory  # noqa: E402


class MemoryTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.proc = self.root / "proc"
        self.groups = self.root / "groups"
        self.path = self.root / "plasmawatch-memory.log"
        (self.proc / "self").mkdir(parents=True)
        (self.proc / "self/cgroup").write_text("0::/user/steam.service\n")

    def process(self, pid, name, unit="steam.service", rss=123):
        base = self.proc / str(pid)
        (base / "fd").mkdir(parents=True)
        (base / "fdinfo").mkdir()
        (base / "status").write_text(
            f"Name:\t{name}\nVmRSS:\t{rss} kB\nVmSwap: 33 kB\nRssAnon: 54 kB\nVmHWM: 999 kB\n")
        (base / "cgroup").write_text(f"0::/user/{unit}\n")
        return base

    def test_separate_scopes_and_no_raw_process_text(self):
        self.process(1, "kwin_wayland")
        self.process(2, "private-title", "sensitive.scope", 500)
        self.process(3, "chrome", "app-flatpak-io.github.chromium_frame.ChromiumFrame.Devel-12.scope")
        (self.proc / "meminfo").write_text("MemAvailable: 99 kB\nSwapFree: 18 kB\n")
        (self.proc / "pressure").mkdir()
        (self.proc / "pressure/memory").write_text("some avg10=1.42 avg60=0.00\n")
        cg = self.groups / "user/steam.service"
        cg.mkdir(parents=True)
        (cg / "memory.stat").write_text("anon 4096\nfile 2048\nshmem 1024\n")
        (cg / "memory.current").write_text("8192\n")
        line = memory.sample(self.proc, self.groups)
        self.assertIn("MemAvailable=99 | SwapFree=18 | some10=1.42", line)
        self.assertIn("group=steam.service current=8 peak=? anon=4 file=2 shmem=1", line)
        self.assertIn("kwin_wayland*[1] VmRSS=123 RssAnon=54 VmSwap=33 VmHWM=999", line)
        self.assertIn("chromium-frame[3]", line)
        self.assertIn("other[2] VmRSS=500", line)
        self.assertNotIn("private-title", line)
        self.assertNotIn("sensitive", line)

    def test_duplicate_descriptors_and_inaccessible_graphics(self):
        pid = self.process(7, "ft-screens")
        for n, target, data in [
            (1, "/dmabuf:", "ino: 50\nsize: 8192"),
            (2, "/dmabuf:", "ino: 50\nsize: 8192"),
            (3, "/dmabuf:", "ino: 55\nsize: 4096"),
            (4, "/dev/dri/renderD128", "drm-client-id: 1\ndrm-resident-memory: 123 KiB"),
            (5, "/dev/dri/renderD128", "drm-client-id: 1\ndrm-resident-memory: 123 KiB"),
            (6, "/dev/dri/renderD128", "drm-client-id: 2\ndrm-resident-memory: 7 KiB"),
            (7, "/home/private.txt", "ino: 2\nsize: 4096"),
        ]:
            (pid / "fd" / str(n)).symlink_to(target)
            (pid / "fdinfo" / str(n)).write_text(data)
        self.assertEqual(memory.graphics(pid), "dma=2/12 drm=130")
        (pid / "fdinfo/1").unlink()
        self.assertIn("partial", memory.graphics(pid))
        with patch.object(os, "scandir", side_effect=PermissionError):
            self.assertEqual(memory.graphics(pid), "gpu=?")

    def test_keep_compositors_under_load_and_skip_vanished_pid(self):
        for i in range(50):
            self.process(i + 1, "steamwebhelper", rss=500)
        self.process(72, "ft-screens", "container", rss=1)
        self.process(73, "chrome").joinpath("status").unlink()
        line = memory.sample(self.proc, self.groups)
        self.assertIn("ft-screens[72]", line)
        self.assertNotIn("[73]", line)
        self.assertEqual(line.count("VmRSS="), memory.MAX_PROCESSES)

    def test_private_rotation_and_report_after_recovery(self):
        with patch.object(memory, "MAX_LOG", 80):
            for line in ("a periodic before", "b stall=KWin during", "c periodic after",
                         "d periodic next", "e periodic last"):
                memory.append(self.path, line)
        self.assertEqual(self.path.stat().st_mode & 0o777, 0o600)
        self.assertTrue(self.path.with_suffix(".log.1").exists())
        self.assertLessEqual(self.path.stat().st_size, 80)
        # Exercise the actual report section without collecting a host report.
        script = (SESSION.parent / "scripts/report.sh").read_text()
        section = script[script.index('  if [ -f "$memory"'):script.index('  section "Screens')]
        report = subprocess.check_output(["bash", "-c", 'section() { :; }; memory=$1\n' + section,
                                          "_", str(self.path)], text=True)
        self.assertEqual(report.splitlines(), ["a periodic before", "b stall=KWin during",
                                               "d periodic next", "e periodic last"])

    def test_stalls_coalesce_and_polling_recovers_from_write_failure(self):
        errors = []
        h = memory.History(errors.append)
        h.stalled("KWin")
        h.stalled("plasmashell")
        self.assertEqual(h.requests.qsize(), 1)
        reasons = []
        def record(path, line):
            reasons.append(line.split()[1])
            if len(reasons) == 1:
                raise OSError("full disk")

        with patch.object(memory.os, "nice"), patch.object(memory, "sample", return_value="ok"), \
                patch.object(memory, "append", side_effect=record), \
                patch.object(h.requests, "get", side_effect=["KWin", queue.Empty, StopIteration]):
            with self.assertRaises(StopIteration):
                h.run()
        self.assertEqual(reasons, ["start", "stall=KWin", "periodic"])
        self.assertEqual(errors, ["memory history unavailable (OSError)"])


if __name__ == "__main__":
    unittest.main()
