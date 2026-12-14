"""The Frametop Installer's Quest 3 hand model, offline: when it's offered, the command it starts in the install's
service (host commands recorded, nothing run), and what the progress page reads from extract.sh's lines, the test
run's (host/fake-quest.sh) included."""
import os
import pathlib
import subprocess
import sys
import unittest
from unittest.mock import patch

REPO = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "installer"))
sys.path.insert(0, str(REPO / "installer" / "tests"))
from frametop_installer import host, job, quest  # noqa: E402
from test_job import Temp  # noqa: E402

HOST = REPO / "installer" / "host"


class Offered(unittest.TestCase):
    def test_experimental_with_extract_only(self):
        self.assertTrue(quest.available("experimental", True))
        self.assertFalse(quest.available("experimental", False))
        self.assertFalse(quest.available("stable", True, env={}))
        self.assertFalse(quest.available("", True, env={}))
        self.assertTrue(quest.available("stable", True, env={quest.FORCE: "1"}))   # for testing
        self.assertFalse(quest.available("stable", False, env={quest.FORCE: "1"}))

    def test_the_release_script_it_runs_exists(self):
        self.assertTrue((REPO / host.QUEST_EXTRACT.relative_to(host.CURRENT)).is_file())


class Start(Temp):
    def test_runs_extract_sh_with_askpass(self):
        self.assertEqual(job.start_quest(True), "")
        cmd = next(c for c in self.calls if c[0] == "systemd-run")
        self.assertIn(f"--unit={job.UNIT}", cmd)
        self.assertIn(f"--setenv=SUDO_ASKPASS={host.BIN / 'askpass'}", cmd)
        tail = cmd[cmd.index("/usr/bin/bash"):]
        self.assertEqual(tail, ["/usr/bin/bash", str(host.BIN / "run-install.sh"), str(host.CACHE), "0", "--",
                                "/usr/bin/bash", str(host.QUEST_EXTRACT)])
        state = job.load_state()
        self.assertEqual((state["kind"], state["sudo"], state["restart"]), ("quest", True, False))

    def test_from_an_export_without_a_password(self):
        self.assertEqual(job.start_quest(False, export="/run/user/1000/doc/ab12/runtime.zip"), "")
        cmd = next(c for c in self.calls if c[0] == "systemd-run")
        self.assertFalse([a for a in cmd if a.startswith("--setenv=SUDO_ASKPASS")])
        self.assertEqual(cmd[-4:], ["/usr/bin/bash", str(host.QUEST_EXTRACT), "--export",
                                    "/run/user/1000/doc/ab12/runtime.zip"])
        self.assertEqual((job.load_state()["sudo"], job.load_state()["export"]), (False, True))   # (for its words)

    def test_a_dollar_in_the_export_path_isnt_expanded(self):
        # systemd-run's command line expands $NAME and ${NAME}: $$ is a $
        job.start_quest(False, export="/home/a/Quest ${HOME} $x.zip")
        cmd = next(c for c in self.calls if c[0] == "systemd-run")
        self.assertEqual(cmd[-1], "/home/a/Quest $${HOME} $$x.zip")

    def test_an_export_on_a_release_that_cant_read_one(self):
        # the installer's own firmware reader, staged in BIN/quest, on the installed release
        self.assertEqual(job.start_quest(False, export="/e.zip", bundled=True), "")
        cmd = next(c for c in self.calls if c[0] == "systemd-run")
        self.assertEqual(cmd[-6:], ["/usr/bin/env", f"FRAMETOP_RELEASE={host.CURRENT}", "/usr/bin/bash",
                                    str(host.BIN / "quest" / "extract.sh"), "--export", "/e.zip"])
        for name in host.QUEST_FILES:
            staged = host.BIN / "quest" / name
            self.assertEqual(staged.read_bytes(), (REPO / "hands" / "quest" / name).read_bytes(), name)
        self.assertEqual(job.quest_args(bundled=True), ["/usr/bin/bash", str(host.QUEST_EXTRACT)])   # (USB: its own)

    def test_the_app_carries_the_export_reader(self):
        build = (REPO / "installer/flatpak/build.sh").read_text()
        self.assertIn('"$root"/hands/quest/{' + ",".join(host.QUEST_FILES) + '}', build)
        self.assertIn('install -d "$share/quest"', build)

    def test_an_export_test_run(self):
        job.start_quest(True, dry_run=True, export="/x.zip")
        cmd = next(c for c in self.calls if c[0] == "systemd-run")
        self.assertEqual(cmd[-4:], ["/usr/bin/bash", str(host.BIN / "fake-quest.sh"), "--export", "/x.zip"])

    def test_runtime_only_releases_need_the_bundled_reader(self):
        script = self.cache / "extract.sh"
        script.parent.mkdir(exist_ok=True)
        script.write_text("--export) from_export")
        with patch.object(host, "QUEST_EXTRACT", script), patch.object(host, "exists", pathlib.Path.exists):
            self.assertFalse(host.quest_extract_reads_firmware())
            script.with_name("questota.py").touch()
            self.assertTrue(host.quest_extract_reads_firmware())

    def test_a_test_run(self):
        job.start_quest(True, dry_run=True)
        cmd = next(c for c in self.calls if c[0] == "systemd-run")
        self.assertEqual(cmd[-2:], ["/usr/bin/bash", str(host.BIN / "fake-quest.sh")])


class Reading(unittest.TestCase):
    def test_steps_waits_and_the_end(self):
        p = quest.Progress()
        new = p.feed(b'quest: {"step": "usb", "n": 1, "of": 6, "say": "Waiting for the Quest 3"}\n'
                     b'quest: {"wait": "unauthorized", "say": "Allow it"}\n')
        self.assertEqual((p.step, p.download), ("Waiting for the Quest 3", "Allow it"))
        self.assertEqual(new, ["Waiting for the Quest 3", "Allow it"])
        self.assertAlmostEqual(p.fraction, quest.STEPS.index("usb") / len(quest.STEPS))
        p.feed(b'quest: {"step": "pull", "say": "Copying"}\nquest: {"done": "/q"}\n')
        self.assertEqual((p.step, p.download, p.done), ("Copying", "", "/q"))
        p.feed(b'Quest hand model: /q (int8)\nquest: {"error": "no"}\n')
        self.assertEqual(p.error, "no")
        self.assertEqual(p.lines[-2:], ["Quest hand model: /q (int8)", "Stopped: no"])

    def test_other_lines_and_bad_json(self):
        p = quest.Progress()
        self.assertEqual(p.feed(b"quest: {not json\nDownloading nothing\n"), ["quest: {not json", "Downloading nothing"])
        self.assertIsNone(quest.parse('quest: [1]'))

    def test_the_test_runs_lines_from_an_export(self):
        r = subprocess.run(["bash", str(HOST / "fake-quest.sh"), "--export", "/x.zip"], capture_output=True,
                           timeout=30, env=dict(os.environ, FAKE_SLEEP="0", SUDO_ASKPASS=""))
        self.assertEqual(r.returncode, 0)
        p = quest.Progress()
        steps = []
        for line in r.stdout.decode().splitlines():
            what = quest.parse(line)
            if what and "step" in what:
                steps.append(what["step"])
        p.feed(r.stdout)
        p.flush()
        self.assertEqual(steps, ["read", "fetch", "build", "split", "install", "engine", "check"])
        self.assertTrue(all(s in quest.STEPS for s in steps))
        self.assertTrue(p.done)

    def test_the_test_runs_lines(self):
        for rc in ("0", "1"):
            r = subprocess.run(["bash", str(HOST / "fake-quest.sh")], capture_output=True, timeout=30,
                               env=dict(os.environ, FAKE_SLEEP="0", FAKE_RC=rc, SUDO_ASKPASS=""))
            self.assertEqual(r.returncode, int(rc))
            p = quest.Progress()
            p.feed(r.stdout)
            p.flush()
            if rc == "0":
                self.assertEqual((p.error, p.step), ("", "Checking that hand tracking loads it"))
                self.assertTrue(p.done)
            else:
                self.assertTrue(p.error)
                self.assertFalse(p.done)


if __name__ == "__main__":
    unittest.main()
