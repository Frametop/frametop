#!/usr/bin/env python3
"""Tests for session/quickaccess.sh, Quick Access without the desktop: it waits for SteamVR, stands
aside for a desktop that runs or is starting or ending (its ft-screens, or its unit frametop-desktop),
and otherwise runs ft-screens --quick-only, on a Wayland socket of its own. A copy of the script runs
in a temporary tree with stand-ins for in-box, pgrep and systemctl (nothing real starts or stops).

  python3 session/tests/test_quickaccess.py
"""
import os
import shutil
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.realpath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))

STUBS = {
    "scripts/in-box": '#!/bin/bash\necho "in-box $*" >> "$STATE/log"\n',
    # what runs: the names in $STATE/procs; and frametop-desktop's state in $STATE/desktop-unit
    "bin/pgrep": '#!/bin/bash\n[ "$1" = -x ] && grep -qx "$2" "$STATE/procs" 2>/dev/null\n',
    "bin/systemctl": '#!/bin/bash\ncat "$STATE/desktop-unit" 2>/dev/null || echo inactive\n',
    # each wait: the next of $STATE/then's lines becomes what runs (none left: it stays)
    "bin/sleep": """#!/bin/bash
[ -s "$STATE/then" ] || exit 0
head -n 1 "$STATE/then" | tr ' ' '\\n' > "$STATE/procs"; sed -i 1d "$STATE/then"
""",
}


class QuickAccess(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp()
        t = lambda *p: os.path.join(self.tmp, *p)
        for d in ("tree/session", "home", "state"):
            os.makedirs(t(d))
        shutil.copy(os.path.join(REPO, "session", "quickaccess.sh"), t("tree/session"))
        for path, text in STUBS.items():
            os.makedirs(os.path.dirname(t("tree", path)), exist_ok=True)
            with open(t("tree", path), "w") as f:
                f.write(text)
            os.chmod(t("tree", path), 0o755)
        self.state = t("state")
        self.env = dict(os.environ, HOME=t("home"), STATE=self.state, FT_QUICK_WAIT="5",
                        PATH=t("tree", "bin") + os.pathsep + os.environ["PATH"])
        self.script = t("tree", "session", "quickaccess.sh")

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def write(self, name, text):
        with open(os.path.join(self.state, name), "w") as f:
            f.write(text)

    def run_it(self, procs=("vrserver", "vrcompositor"), then=(), unit="inactive"):
        self.write("procs", "\n".join(procs) + "\n")
        self.write("then", "".join(" ".join(p) + "\n" for p in then))
        self.write("desktop-unit", unit + "\n")
        p = subprocess.run(["bash", self.script], env=self.env, capture_output=True, text=True, timeout=20)
        try:
            with open(os.path.join(self.state, "log")) as f:
                log = f.read()
        except FileNotFoundError:
            log = ""
        return p.returncode, p.stdout + p.stderr, log

    def test_starts_ft_screens_alone(self):
        code, out, log = self.run_it()
        self.assertEqual(code, 0, out)
        self.assertIn("screens/build/ft-screens --quick-only", log)
        self.assertIn("--socket ft-quickaccess-0", log)  # not the desktop's ft-screens-0
        self.assertTrue(os.path.isdir(os.path.join(self.tmp, "home/.local/state/frametop")))

    def test_waits_for_steamvr(self):
        code, out, log = self.run_it(procs=(), then=[("vrserver",), ("vrserver", "vrcompositor")])
        self.assertEqual(code, 0, out)
        self.assertIn("--quick-only", log)

    def test_no_steamvr(self):
        code, out, log = self.run_it(procs=())
        self.assertEqual(code, 1)
        self.assertIn("SteamVR isn't running", out)
        self.assertEqual(log, "")

    def test_desktop_running(self):
        code, out, log = self.run_it(procs=("vrserver", "vrcompositor", "ft-screens"))
        self.assertEqual(code, 0)  # (not a failure: the unit isn't started again)
        self.assertIn("desktop is running", out)
        self.assertEqual(log, "")

    def test_desktop_unit_starting_or_ending(self):
        for state in ("activating", "active", "deactivating"):
            with self.subTest(state=state):
                code, out, log = self.run_it(unit=state)
                self.assertEqual((code, log), (0, ""), out)

    def test_waits_for_a_desktop_that_ends(self):
        # "desktop down" starts it while the session's ft-screens is still going
        code, out, log = self.run_it(procs=("vrserver", "vrcompositor", "ft-screens"),
                                     then=[("vrserver", "vrcompositor", "ft-screens"), ("vrserver", "vrcompositor")])
        self.assertEqual(code, 0, out)
        self.assertIn("--quick-only", log)

    def test_dry(self):
        self.env["FT_QUICK_DRY"] = "1"
        code, out, log = self.run_it()
        self.assertEqual(code, 0)
        self.assertIn("would start", out)
        self.assertEqual(log, "")


if __name__ == "__main__":
    unittest.main()
