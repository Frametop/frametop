"""desktops.sh relay install, offline: what it does to a relay in each state systemd can report.
A relay that runs or is starting is restarted onto the new unit; a failed one is started again
only while its fd store still holds the virtual devices SteamVR has (else a new relay under a
running SteamVR would grab the mouse); any other is only enabled. systemctl is a stub that
answers ActiveState and NFileDescriptorStore from the test and logs every call; ssh and sudo
refuse. FRAME_LOCAL=1 and FT_TEST_UNIT_DIR keep it off the network and out of the real home."""
import pathlib
import subprocess
import tempfile
import unittest

REPO = pathlib.Path(__file__).resolve().parents[2]
UNIT = "frametop-input-relay.service"

SYSTEMCTL = """#!/bin/sh
printf '%s\\n' "$*" >>"$STUB_LOG"
case "$*" in
  *"-p ActiveState"*) echo "$RELAY_STATE" ;;
  *"-p NFileDescriptorStore"*) echo "$RELAY_FDS" ;;
esac
"""
REFUSE = '#!/bin/sh\necho "$(basename "$0") is not for tests" >&2\nexit 99\n'


class RelayInstall(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        root = pathlib.Path(self.tmp.name)
        self.home, self.bin, self.units, self.log = root / "home", root / "bin", root / "units", root / "stub.log"
        for d in (self.home, self.bin, self.units):
            d.mkdir()
        for name, text in (("systemctl", SYSTEMCTL), ("ssh", REFUSE), ("sudo", REFUSE)):
            (self.bin / name).write_text(text)
            (self.bin / name).chmod(0o755)

    def tearDown(self):
        self.tmp.cleanup()

    def install(self, state, fds="0"):
        """desktops.sh relay install with the relay in state, fds stored; (its output, the
        systemctl calls that change something)."""
        env = {"HOME": str(self.home), "PATH": f"{self.bin}:/usr/bin:/bin", "FRAME_LOCAL": "1",
               "FT_TEST_UNIT_DIR": str(self.units), "STUB_LOG": str(self.log),
               "RELAY_STATE": state, "RELAY_FDS": fds}
        r = subprocess.run([str(REPO / "desktops.sh"), "relay", "install"], env=env, capture_output=True,
                           text=True, timeout=60, stdin=subprocess.DEVNULL)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertTrue((self.units / UNIT).exists(), "the unit is put in place")
        calls = [c for c in self.log.read_text().splitlines() if not c.startswith("--user show ")]
        return r.stdout.strip(), calls

    def test_running_is_restarted(self):
        for state in ("active", "activating", "reloading"):
            with self.subTest(state=state):
                self.log.write_text("")
                out, calls = self.install(state, "3")
                self.assertEqual(calls, ["--user daemon-reload", f"--user enable {UNIT}", f"--user restart {UNIT}"])
                self.assertEqual(out, "enabled, and restarted onto this version")

    def test_failed_holding_its_devices_starts_again(self):
        out, calls = self.install("failed", "3")
        self.assertEqual(calls, ["--user daemon-reload", f"--user enable {UNIT}",
                                 f"--user reset-failed {UNIT}", f"--user restart {UNIT}"])
        self.assertIn("started again onto this version", out)

    def test_failed_holding_nothing_is_only_enabled(self):
        for fds in ("0", ""):
            with self.subTest(fds=fds):
                self.log.write_text("")
                out, calls = self.install("failed", fds)
                self.assertEqual(calls, ["--user daemon-reload", f"--user enable {UNIT}"])
                self.assertIn("it had failed", out)

    def test_stopped_is_only_enabled(self):
        for state in ("inactive", ""):
            with self.subTest(state=state):
                self.log.write_text("")
                out, calls = self.install(state, "3")
                self.assertEqual(calls, ["--user daemon-reload", f"--user enable {UNIT}"])
                self.assertEqual(out, "enabled; starts before SteamVR on the next reboot or SteamVR restart")


if __name__ == "__main__":
    unittest.main()
