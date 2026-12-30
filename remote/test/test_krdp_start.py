"""Remote access's capture server, offline: krdp_start.py's command line, and
session/remote-desktop.sh starting it on the primary screen, on the desktop's own D-Bus, and again
when krdpserver ends (vnc-bridge.sh ends it when the layout changes). The script runs in a scratch
tree with a fake ft-layout, in-box and pgrep; no container, no desktop.

  python3 remote/test/test_krdp_start.py
"""
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "remote"))
import krdp_start  # noqa: E402


class Command(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix="ft-krdp-start-test-"))
        self.addCleanup(shutil.rmtree, self.tmp)
        (self.tmp / "password").write_text("s3cret\n")
        self.lib = self.tmp / "pointer.so"
        self.lib.touch()

    def command(self, name="WL-2", x="1920", y="120", scale="1500", lib=None):
        return krdp_start.command(name, x, y, scale, "3390", str(self.tmp), ["WL-0", "WL-2", "WL-5"],
                                  {"HOME": "/h"}, str(lib or self.lib))

    def test_serves_that_screen_alone(self):
        cmd, env = self.command()
        self.assertEqual(cmd[:4], ["krdpserver", "--plasma", "--monitor", "1"])  # Qt's number, not WL-2's
        self.assertEqual(cmd[cmd.index("--address") + 1], "127.0.0.1")
        self.assertEqual(cmd[cmd.index("-p") + 1], "s3cret")
        self.assertEqual(env, {"HOME": "/h", "LD_PRELOAD": str(self.lib), "FT_KRDP_POINTER": "1920 120 1500"})

    def test_no_such_screen(self):
        with self.assertRaises(LookupError):
            self.command("WL-1")

    def test_without_the_library_only_where_clicks_would_hit(self):
        gone = self.tmp / "gone.so"
        self.assertNotIn("LD_PRELOAD", self.command("WL-0", "0", "0", "1000", gone)[1])
        with self.assertRaises(OSError):
            self.command(lib=gone)


class Script(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix="ft-remote-desktop-test-"))
        self.addCleanup(shutil.rmtree, self.tmp)
        for folder in ("session", "scripts", "layout", "conf", "bin", "home/.config", "run"):
            (self.tmp / folder).mkdir(parents=True)
        shutil.copy(ROOT / "session/remote-desktop.sh", self.tmp / "session")
        (self.tmp / "conf/ft_pinlock.py").write_text("def enabled():\n    return False\n")
        creds = self.tmp / "home/.config/frametop-remote"
        creds.mkdir()
        (creds / "cert.pem").write_text("x")
        self.socket = socket.socket(socket.AF_UNIX)
        self.addCleanup(self.socket.close)
        self.socket.bind(str(self.tmp / "run/wayland-0"))
        self.env = {"HOME": str(self.tmp / "home"), "PATH": f"{self.tmp}/bin:{os.environ['PATH']}"}
        self.script("bin/sleep", "exit 0")
        self.script("layout/ft-layout", f"cat {self.tmp}/view")
        # The desktop's shell, and the login session's before it
        shells = [subprocess.Popen([sys.executable, "-c", "input()"], stdin=subprocess.PIPE,
                                   env={"XDG_CONFIG_HOME": f"{self.tmp}/home/{folder}",
                                        "DBUS_SESSION_BUS_ADDRESS": bus})
                  for folder, bus in ((".config", "unix:path=/login"), (".config/frametop", "unix:path=/desktop"))]
        self.addCleanup(lambda: [p.communicate(b"\n") for p in shells])
        self.script("bin/pgrep", "printf '%s\\n' " + " ".join(str(p.pid) for p in shells))

    def script(self, path, body):
        (self.tmp / path).write_text(f"#!/bin/bash\n{body}\n")
        (self.tmp / path).chmod(0o755)

    def run_it(self):
        return subprocess.run([self.tmp / "session/remote-desktop.sh", self.tmp / "run"], env=self.env,
                              capture_output=True, text=True, timeout=30)

    def test_follows_the_layout_on_the_desktops_bus(self):
        (self.tmp / "view").write_text("WL-0 0 0 1920 1080 1000\n")
        # krdp's first run: the layout changes and it's ended. Its second: the desktop ends.
        self.script("scripts/in-box", f"""cat {self.tmp}/run/remote-view >> {self.tmp}/ran
printf '%s\\n' "$*" >> {self.tmp}/args
if [ -e {self.tmp}/again ]; then rm {self.tmp}/run/wayland-0; fi
touch {self.tmp}/again; echo 'WL-1 1920 0 2560 1440 1500' > {self.tmp}/view; exit 1""")
        out = self.run_it()
        self.assertEqual(out.returncode, 0, out.stderr)
        self.assertEqual((self.tmp / "ran").read_text(), "WL-0 0 0 1920 1080 1000\nWL-1 1920 0 2560 1440 1500\n")
        first, second = (self.tmp / "args").read_text().splitlines()
        self.assertIn("DBUS_SESSION_BUS_ADDRESS=unix:path=/desktop ", first)
        self.assertIn("krdp_start.py WL-0 0 0 1000 3390 ", first)
        self.assertIn("krdp_start.py WL-1 1920 0 1500 3390 ", second)
        password = (self.tmp / "home/.config/frametop-remote/password").read_text().strip()
        self.assertNotIn(password, first)  # it stays on the host's process list otherwise
        self.assertFalse((self.tmp / "run/remote-view").exists())

    def test_gives_up_when_krdp_keeps_ending(self):
        (self.tmp / "view").write_text("WL-0 0 0 1920 1080 1000\n")
        self.script("scripts/in-box", f"echo x >> {self.tmp}/runs; exit 1")
        out = self.run_it()
        self.assertEqual((out.returncode, (self.tmp / "runs").read_text().count("x")), (1, 5))
        self.assertIn("giving up", out.stderr)

    def test_no_screens(self):
        (self.tmp / "view").write_text("")
        out = self.run_it()
        self.assertEqual(out.returncode, 1)
        self.assertIn("couldn't read", out.stderr)


if __name__ == "__main__":
    unittest.main()
