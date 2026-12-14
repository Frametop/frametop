"""install.sh, offline: every question comes before any step, the password is asked once, and only
when a picked part needs it, and sudo forgets it when the install ends (DEE-331).

It runs the real install.sh in a temp copy of the repo where every script install.sh calls is a
stub that logs its name. sudo, systemctl, getcap and passwd are stubs on PATH that log and change
nothing; HOME is a temp folder. The privileged installers' stubs call the real frame_sudo
(scripts/_env.sh), as they do. install.sh runs with a pseudo-terminal as its terminal and stdin,
so its questions and sudo's /dev/tty path are the ones a person in Konsole gets."""
import fcntl
import os
import pathlib
import re
import shutil
import signal
import subprocess
import tempfile
import termios
import time
import unittest

REPO = pathlib.Path(__file__).resolve().parents[2]
PROMPT = re.compile(r"\[(Y/n|y/N)\] ")
PRIVILEGED = {"hands/run.sh", "npu/install.sh", "hands/rec/install.sh", "gaze/tracker/install.sh", "setup/bluetooth/install.sh"}

# Camera recording's installer: privileged as those are, but only asked for where the headset has
# the Arcturus camera module, which its stub says only with FAKE_CAMERA=1.
CAMERA = "camrec/install.sh"

STEP_STUB = r"""#!/bin/bash
rel=${0#"$FAKE_ROOT"/}
[ "$rel $*" = "camrec/install.sh module" ] && { [ "${FAKE_CAMERA:-0}" = 1 ]; exit; }
printf 'STEP %s %s\n' "$rel" "$*" | tee -a "$FAKE_LOG"
case " $FAKE_FAIL " in *" $rel "*) exit 1 ;; esac
case " ${FAKE_NOT_STARTED:-} " in *" $rel "*) exit 3 ;; esac   # npu/install.sh: in place, not started yet
[ "$rel $1 ${2:-}" = "npu/install.sh install --quest" ] && [ "${FAKE_NO_QUEST:-0}" = 1 ] && exit 4   # tree.sh refused it
[ "$rel" = hands/run.sh ] && [ -n "${FAKE_STEP_SLEEP:-}" ] && sleep "$FAKE_STEP_SLEEP"
# hands/run.sh sets ft-camd's capabilities only when they're missing, and camrec/install.sh ft-camgrab's
if [ -n "$PRIVILEGED" ] && ! { [ "${FAKE_CAPS:-0}" = 1 ] && [ "${rel#hands/}${rel#camrec/}" != "$rel$rel" ]; }; then
  . "$FAKE_ROOT/scripts/_env.sh"
  frame_sudo true
fi
[ "$rel" = gaze/tracker/install.sh ] && touch "$FAKE_STATE/eyegrab"
exit 0
"""
# sudo with its timestamp (a file): -v asks and keeps it, -n works only with it (or NOPASSWD),
# -k forgets it, and a plain sudo COMMAND without it logs SUDO-ASKED: a prompt mid-install.
# FAKE_SUDO: ok (the password is right), deny (it isn't), nopasswd (sudoers needs none).
SUDO = r"""#!/bin/bash
ts=$FAKE_STATE/sudo-ts mode=${FAKE_SUDO:-ok}
printf 'SUDO %s\n' "$*" >>"$FAKE_LOG"
case "$1" in
  -k) rm -f "$ts"; exit 0 ;;
  -A) exit 0 ;;
  -n) [ "$mode" = nopasswd ] || [ -e "$ts" ]; exit ;;
  -v) [ "$mode" = deny ] && exit 1; touch "$ts"; exit 0 ;;
esac
if [ "$mode" != nopasswd ] && [ ! -e "$ts" ]; then
  printf 'SUDO-ASKED %s\n' "$*" >>"$FAKE_LOG"
  [ "$mode" = deny ] && exit 1
  touch "$ts"
fi
exit 0
"""
SYSTEMCTL = r"""#!/bin/bash
case "$*" in *restart*steamvr*) printf 'SYSTEMCTL %s\n' "$*" >>"$FAKE_LOG" ;; esac
case "$*" in *is-enabled*frametop-eyegrab*) [ -e "$FAKE_STATE/eyegrab" ]; exit ;; esac
case "$*" in *is-enabled*ft-npud*) [ -e "$FAKE_STATE/npud" ]; exit ;; esac
# a Full Keyboard of the person's own (install.sh asks which to use): only with FAKE_OWN_KEYBOARD=1
case "$*" in *is-enabled*framekeyboard-autostart*) [ "${FAKE_OWN_KEYBOARD:-0}" = 1 ]; exit ;; esac
exit 0
"""
GETCAP = r"""#!/bin/bash
[ "${FAKE_CAPS:-0}" = 1 ] && echo "$1 cap_dac_read_search,cap_sys_ptrace,cap_perfmon=ep"
exit 0
"""
PASSWD = r"""#!/bin/bash
echo "$2 ${FAKE_PASSWD:-P} 2026-01-01 0 99999 7 -1"
"""


class InstallOnce(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(prefix="ft-install-once-")
        base = pathlib.Path(self.tmp.name)
        self.root, self.home, self.bin, self.state = (base / n for n in ("frametop", "home", "bin", "state"))
        for d in (self.root / "scripts", self.home / ".config", self.home / ".local/bin", self.bin, self.state):
            d.mkdir(parents=True)
        self.log = base / "log"
        self.log.write_text("")
        shutil.copy(REPO / "install.sh", self.root / "install.sh")
        shutil.copy(REPO / "scripts/_env.sh", self.root / "scripts/_env.sh")
        for rel in set(re.findall(r'\$root/([\w./-]+)', (REPO / "install.sh").read_text())):
            if rel != "scripts/_env.sh" and not rel.startswith("."):   # .frametop-release: a release's marker
                stub = STEP_STUB.replace('[ -n "$PRIVILEGED" ]', "true" if rel in PRIVILEGED | {CAMERA} else "false")
                self.write(self.root / rel, stub)
        (self.root / "hands/handsmode.py").write_text("print('handsmode stub')\n")
        for name, text in (("sudo", SUDO), ("systemctl", SYSTEMCTL), ("getcap", GETCAP), ("passwd", PASSWD)):
            self.write(self.bin / name, text)
        self.write(self.home / ".local/bin/distrobox", "#!/bin/bash\necho 'distrobox: 1.8.2.5'\n")
        self.conf = self.home / ".config/frametop.conf"
        self.conf.write_text("POINTER=1\n")

    def tearDown(self):
        self.tmp.cleanup()

    @staticmethod
    def write(path, text):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)
        path.chmod(0o755)

    def release(self):
        (self.root / ".frametop-release").write_text("VERSION=0.0.0-test\nCOMMIT=0\n")

    def run_install(self, answers="", args=(), tty=True, during=None, offer_fsdemo=False, **env):
        # FrameSpace's demo apps are the last question; the tests of the others leave it out
        if not offer_fsdemo and not any("framespace-demo" in a for a in args):
            args = (*args, "--no-framespace-demo")
        e = {"HOME": str(self.home), "PATH": f"{self.bin}:/usr/bin:/bin", "FRAME_LOCAL": "1",
             "FAKE_ROOT": str(self.root), "FAKE_LOG": str(self.log), "FAKE_STATE": str(self.state),
             "FAKE_FAIL": "", "FRAMETOP_SUDO_REFRESH": "50", "LANG": "C.UTF-8"}
        e.update(env)
        cmd = ["bash", str(self.root / "install.sh"), *args]
        if not tty:
            r = subprocess.run(cmd, env=e, input=answers, capture_output=True, text=True, timeout=60)
            return r.returncode, r.stdout + r.stderr
        master, slave = os.openpty()
        try:
            p = subprocess.Popen(cmd, env=e, stdin=slave, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                 start_new_session=True, text=True,
                                 preexec_fn=lambda: fcntl.ioctl(0, termios.TIOCSCTTY, 0))
            os.close(slave)
            slave = None
            # One line per answer; then end-of-file, so a question nobody planned for takes its
            # default rather than waiting (the prompt count catches it).
            os.write(master, "".join(a + "\n" for a in answers).encode() + b"\x04" * 4)
            if during:
                during(p)
            out, _ = p.communicate(timeout=60)
            return p.returncode, out
        finally:
            os.close(master)
            if slave is not None:
                os.close(slave)

    def entries(self):
        return self.log.read_text().splitlines()

    def cached(self):
        (self.state / "sudo-ts").write_text("")

    def asked(self):
        """Every password prompt: sudo_once's, and any a step's sudo would show."""
        return [l for l in self.entries() if l.startswith("SUDO -v -p") or l.startswith("SUDO-ASKED")]

    def sudo_calls(self):
        return [line[5:] for line in self.entries() if line.startswith("SUDO ")]

    def steps(self):
        return [line.split()[1] for line in self.entries() if line.startswith("STEP ")]

    def assert_questions_first(self, out):
        prompts = [m.start() for m in PROMPT.finditer(out)]
        first_step = out.index("STEP ")
        self.assertTrue(prompts, out)
        self.assertLess(max(prompts), first_step, "a question came after a step:\n" + out)

    def test_release_asks_everything_first_then_the_password_once(self):
        self.release()
        # voice, hands, NPU, Hand Recorder, gaze, eye tracker, Eye Recorder, Together, Bluetooth, restart
        code, out = self.run_install(["y", "y", "y", "y", "y", "y", "y", "n", "y", "n"])
        self.assertEqual(code, 0, out)
        self.assertEqual(len(PROMPT.findall(out)), 10, out)
        self.assert_questions_first(out)
        self.assertIn("Install NPU hand tracking? Recommended", out)
        for part in ("hand tracking: file capabilities", "NPU hand tracking: ft-npud", "our eye tracker: its frame grabber",
                     "the Bluetooth fixes:"):
            self.assertIn(part, out)
        self.assertNotIn("the Hand Recorder: file capabilities", out)   # hand tracking sets them
        calls = self.sudo_calls()
        self.assertEqual(len(self.asked()), 1, self.entries())   # once, and no step asks again
        log = self.entries()
        self.assertLess(log.index(self.asked()[0]), next(i for i, l in enumerate(log) if l.startswith("STEP ")))
        self.assertEqual(calls[-1], "-k", "sudo forgets the password at the end")
        # the installers' own sudo runs (frame_sudo: plain sudo, with the terminal)
        self.assertEqual(calls.count("bash -c true"), 5, calls)  # hands, NPU, recorder, tracker, Bluetooth
        steps = self.steps()
        self.assertLess(steps.index("hands/run.sh"), steps.index("npu/install.sh"), "ft-npud goes in after hand tracking")
        for rel in PRIVILEGED | {"gaze/rec/install.sh", "voice/run.sh", "gaze/run.sh"}:
            self.assertIn(rel, self.steps())

    def test_no_part_that_needs_sudo_means_no_password(self):
        self.release()
        # hands yes, but this release's ft-camd has its capabilities already; no NPU, no tracker, no Bluetooth
        code, out = self.run_install(["y", "y", "n", "y", "y", "n", "n", "n", "n"], FAKE_CAPS="1")
        self.assertEqual(code, 0, out)
        self.assertEqual(len(PROMPT.findall(out)), 9, out)   # no Eye Recorder: no eye tracker
        self.assertNotIn("npu/install.sh", self.steps())
        self.assertIn("NPU hand tracking: skipped. Install it later with: npu/install.sh", out)
        self.assertNotIn("These need your password", out)
        self.assertEqual(self.sudo_calls(), [])
        self.assertNotIn("gaze/tracker/install.sh", self.steps())
        self.assertIn("Install ours later with: gaze/tracker/install.sh", out)

    def test_a_clone_counts_hand_tracking_and_offers_no_recorders(self):
        code, out = self.run_install(["y", "y", "n", "y", "n", "n", "n", "n"], FAKE_CAPS="1")
        self.assertEqual(code, 0, out)
        self.assertEqual(len(PROMPT.findall(out)), 8, out)   # voice, hands, NPU, gaze, tracker, Together, Bluetooth, restart
        self.assertIn("hand tracking: file capabilities", out)   # a clone's build clears them
        self.assertEqual(len(self.asked()), 1, self.entries())

    def test_a_refused_password_skips_those_parts(self):
        self.release()
        code, out = self.run_install(["y", "y", "y", "y", "y", "y", "y", "n", "y", "n", "y"], FAKE_SUDO="deny")
        self.assertEqual(code, 0, out)
        self.assert_questions_first(out)
        self.assertIn("NPU hand tracking: skipped: sudo didn't take the password. Install it later with: npu/install.sh", out)
        steps = self.steps()
        for rel in PRIVILEGED:
            self.assertNotIn(rel, steps)
        self.assertIn("skipped: sudo didn't take the password. Install it later with: hands/run.sh install", out)
        self.assertIn("our eye tracker, which isn't installed", out)   # the Eye Recorder waits for it
        self.assertIn("voice/run.sh", steps)
        self.assertEqual(len(self.asked()), 1, self.entries())   # no step asks again

    def test_a_refused_password_can_stop_the_install(self):
        self.release()
        code, out = self.run_install(["y", "y", "y", "y", "y", "y", "y", "n", "y", "n", "n"], FAKE_SUDO="deny")
        self.assertEqual(code, 1, out)
        self.assertEqual(self.steps(), [])
        self.assertIn("Run the same command again", out)

    def test_no_password_on_the_user(self):
        self.release()
        code, out = self.run_install(["y", "y", "y", "y", "y", "y", "y", "n", "y", "n", "y"], FAKE_PASSWD="NP")
        self.assertEqual(code, 0, out)
        self.assertIn("Your user has no password", out)
        self.assertEqual(self.asked(), [])
        for rel in PRIVILEGED:
            self.assertNotIn(rel, self.steps())

    def test_the_keep_alive_refreshes_and_ends_with_the_install(self):
        code, out = self.run_install(["n", "y", "n", "n", "n", "n", "n"], FRAMETOP_SUDO_REFRESH="1", FAKE_STEP_SLEEP="2.5")
        self.assertEqual(code, 0, out)
        calls = self.sudo_calls()
        self.assertGreaterEqual(calls.count("-n -v"), 1, calls)
        self.assertEqual(calls[-1], "-k")
        time.sleep(2.5)
        self.assertEqual(self.sudo_calls(), calls, "the keep-alive outlived the install")

    def test_a_failed_step_still_ends_the_keep_alive(self):
        code, out = self.run_install(["n", "y", "n", "y", "n", "n", "n", "n"], FAKE_FAIL="gaze/run.sh",
                                     FRAMETOP_SUDO_REFRESH="1")
        self.assertEqual(code, 1, out)
        self.assertIn("Run the same command again", out)
        calls = self.sudo_calls()
        self.assertEqual(calls[-1], "-k", calls)
        time.sleep(2.5)
        self.assertEqual(self.sudo_calls(), calls, "the keep-alive outlived the install")

    def test_yes_never_asks_for_the_password(self):
        self.release()
        code, out = self.run_install(args=["--yes"])   # nothing cached
        self.assertEqual(code, 0, out)
        self.assertEqual(PROMPT.findall(out), [])
        self.assertEqual(self.asked(), [])
        for rel in ("hands/run.sh", "npu/install.sh", "gaze/tracker/install.sh", "hands/rec/install.sh"):
            self.assertNotIn(rel, self.steps())
        self.assertIn("--yes doesn't ask", out)

    def test_yes_keeps_a_password_sudo_has(self):
        self.release()
        self.cached()
        code, out = self.run_install(args=["--yes"])
        self.assertEqual(code, 0, out)
        calls = self.sudo_calls()
        self.assertEqual(self.asked(), [])
        self.assertIn("-n -v", calls)
        self.assertEqual(calls[-1], "-k")
        self.assertIn("hands/run.sh", self.steps())
        self.assertIn("npu/install.sh", self.steps())   # recommended: --yes takes it

    def test_askpass_answers_sudo_itself(self):
        """FrameDrop's install: SUDO_ASKPASS, --yes, no keep-alive of ours."""
        self.release()
        code, out = self.run_install(args=["--yes", "--bluetooth"], SUDO_ASKPASS="/bin/false")
        self.assertEqual(code, 0, out)
        calls = self.sudo_calls()
        self.assertEqual(sorted(set(calls)), ["-A bash -c true"], calls)
        self.assertIn("setup/bluetooth/install.sh", self.steps())

    def test_bluetooth_that_cant_install_doesnt_fail_the_install(self):
        # The last step: its sudo fails when the Frametop Installer's window closed, or "Skip that
        # part" was picked there. Everything else is installed by then.
        self.release()
        code, out = self.run_install(args=["--yes", "--bluetooth"], tty=False, SUDO_ASKPASS="/bin/false",
                                     FAKE_FAIL="setup/bluetooth/install.sh")
        self.assertEqual(code, 0, out)
        self.assertIn("Bluetooth fixes: not installed (above). Try again later with: "
                      "setup/bluetooth/install.sh install", out)
        self.assertIn("== Done", out)

    def test_the_installer_app_leaves_out_gaze_mode(self):
        """The Frametop Installer's install: --yes with the parts it unticked, sudo through askpass."""
        self.release()
        code, out = self.run_install(args=["--yes", "--no-gaze", "--together", "--bluetooth"],
                                     SUDO_ASKPASS="/bin/false")
        self.assertEqual(code, 0, out)
        self.assertEqual(PROMPT.findall(out), [])
        steps = self.steps()
        for rel in ("gaze/run.sh", "gaze/tracker/install.sh", "gaze/rec/install.sh"):
            self.assertNotIn(rel, steps)
        for rel in ("hands/run.sh", "together/run.sh", "setup/bluetooth/install.sh"):
            self.assertIn(rel, steps)
        self.assertIn("gaze mode isn't installed", out)

    def test_the_old_tracker_setting_is_asked_up_front(self):
        self.conf.write_text("POINTER=1\nGAZE_TRACKER=steam\n")
        # voice, hands, gaze, tracker, use ours, Together, Bluetooth, restart
        code, out = self.run_install(["n", "n", "y", "y", "y", "n", "n", "n"])
        self.assertEqual(code, 0, out)
        self.assertEqual(len(PROMPT.findall(out)), 8, out)
        self.assert_questions_first(out)
        self.assertIn("GAZE_TRACKER=auto", self.conf.read_text())

    def test_a_keyboard_of_your_own_is_asked_about_up_front(self):
        # keyboard (keep mine), voice, hands, gaze, Together, Bluetooth, restart
        code, out = self.run_install(["n", "n", "n", "n", "n", "n", "n"], FAKE_OWN_KEYBOARD="1")
        self.assertEqual(code, 0, out)
        self.assertEqual(len(PROMPT.findall(out)), 7, out)
        self.assert_questions_first(out)
        self.assertLess(out.index("Use Frametop's copy of it instead?"), out.index("Install voice dictation?"))
        self.assertIn("Frametop's keyboard: skipped", out)
        self.assertNotIn("keyboard/run.sh", self.steps())
        self.assertNotIn("keyboard/build.sh", self.steps())

    def test_without_one_the_keyboard_installs_unasked(self):
        code, out = self.run_install(["n", "n", "n", "n", "n", "n"])
        self.assertEqual(code, 0, out)
        self.assertEqual(len(PROMPT.findall(out)), 6, out)
        self.assertNotIn("Use Frametop's copy of it instead?", out)
        self.assertIn("keyboard/run.sh", self.steps())

    def test_together_is_asked_up_front_and_installed_at_its_step(self):
        # voice, hands, gaze, Together, Bluetooth, restart
        code, out = self.run_install(["n", "n", "n", "y", "n", "n"])
        self.assertEqual(code, 0, out)
        self.assertEqual(len(PROMPT.findall(out)), 6, out)
        self.assert_questions_first(out)
        self.assertIn("together/run.sh", self.steps())
        self.assertNotIn("These need your password", out)   # its units are the user's own

    def test_together_stays_out_unless_picked_and_yes_keeps_one_that_is_there(self):
        code, out = self.run_install(args=["--yes"])
        self.assertEqual(code, 0, out)
        self.assertNotIn("together/run.sh", self.steps())
        unit = self.home / ".config/systemd/user/frametop-together.service"
        unit.parent.mkdir(parents=True)
        unit.write_text(f"[Service]\nExecStart={self.root}/together/run.sh run\n")
        self.log.write_text("")
        code, out = self.run_install(args=["--yes"])
        self.assertEqual(code, 0, out)
        self.assertIn("together/run.sh", self.steps())
        self.log.write_text("")
        code, out = self.run_install(args=["--yes", "--no-together"])
        self.assertEqual(code, 0, out)
        self.assertNotIn("together/run.sh", self.steps())
        self.assertIn("skipped (--no-together)", out)

    def test_framespace_demo_is_asked_after_together_and_installed_last(self):
        # voice, hands, gaze, Together, FrameSpace demo, Bluetooth, restart
        code, out = self.run_install(["n", "n", "n", "n", "y", "n", "n"], offer_fsdemo=True)
        self.assertEqual(code, 0, out)
        self.assertEqual(len(PROMPT.findall(out)), 7, out)
        self.assertLess(out.index("Install Frametop Together?"), out.index("Install FrameSpace's demo apps?"))
        self.assertLess(out.index("Install FrameSpace's demo apps?"), out.index("Install the Bluetooth fixes?"))
        self.assertEqual(self.steps()[-1], "scripts/framespace-demo.py")
        self.assertIn("== 15/15 FrameSpace demo apps", out)
        self.assertNotIn("SUDO-ASKED", self.log.read_text())

    def test_framespace_demo_stays_out_unless_picked_and_yes_keeps_one_that_is_there(self):
        code, out = self.run_install(args=["--yes"], offer_fsdemo=True)
        self.assertEqual(code, 0, out)
        self.assertNotIn("scripts/framespace-demo.py", self.steps())
        entries = self.home / ".local/share/framespace/menu-entries"
        entries.parent.mkdir(parents=True)
        entries.write_text("")
        self.log.write_text("")
        code, out = self.run_install(args=["--yes"], offer_fsdemo=True)
        self.assertEqual(code, 0, out)
        self.assertIn("scripts/framespace-demo.py", self.steps())
        self.log.write_text("")
        code, out = self.run_install(args=["--yes", "--no-framespace-demo"])
        self.assertEqual(code, 0, out)
        self.assertNotIn("scripts/framespace-demo.py", self.steps())
        self.assertIn("skipped (--no-framespace-demo)", out)
        entries.unlink()
        code, out = self.run_install(args=["--yes", "--framespace-demo"])
        self.assertEqual(code, 0, out)
        self.assertIn("scripts/framespace-demo.py", self.steps())

    def test_a_failed_framespace_demo_doesnt_stop_the_install(self):
        code, out = self.run_install(args=["--yes", "--framespace-demo"], FAKE_FAIL="scripts/framespace-demo.py")
        self.assertEqual(code, 0, out)
        self.assertIn("FrameSpace demo apps: not installed (above)", out)

    def test_restart_is_asked_first_and_done_last(self):
        code, out = self.run_install(["n", "n", "n", "n", "y", "y"])   # ..., Together, Bluetooth, restart
        self.assertEqual(code, 0, out)
        self.assertIn("Restarting SteamVR, as you picked at the start.", out)
        self.assertGreater(out.index("Restarting SteamVR"), out.index("STEP "))
        log = self.entries()
        restart = next(i for i, l in enumerate(log) if l.startswith("SYSTEMCTL"))
        self.assertIn("SUDO -k", log[:restart], "sudo forgets the password before the restart")

    def test_hand_tracking_that_needs_no_sudo_stays_when_sudo_refuses(self):
        self.release()
        # hands, NPU, no recorder, gaze, tracker, no Eye Recorder, no Together, Bluetooth, no restart; go on without
        code, out = self.run_install(["n", "y", "y", "n", "y", "y", "n", "n", "y", "n", "y"], FAKE_SUDO="deny", FAKE_CAPS="1")
        self.assertEqual(code, 0, out)
        steps = self.steps()
        self.assertIn("hands/run.sh", steps)
        self.assertNotIn("npu/install.sh", steps)   # ft-npud is a system service: it always needs sudo
        self.assertNotIn("gaze/tracker/install.sh", steps)
        self.assertNotIn("setup/bluetooth/install.sh", steps)

    def test_nopasswd_needs_no_password_on_the_user(self):
        self.release()
        code, out = self.run_install(["y", "y", "y", "y", "y", "y", "y", "n", "y", "n"], FAKE_SUDO="nopasswd", FAKE_PASSWD="NP")
        self.assertEqual(code, 0, out)
        self.assertNotIn("Your user has no password", out)
        self.assertEqual(self.asked(), [])
        for rel in PRIVILEGED:
            self.assertIn(rel, self.steps())

    def test_npu_hand_tracking_is_renewed_skipped_or_left_with_hand_tracking(self):
        self.release()
        (self.state / "npud").write_text("")   # ft-npud is installed: the question is to update it
        # voice, hands, NPU (update), Hand Recorder, gaze, Together, Bluetooth, restart
        code, out = self.run_install(["n", "y", "y", "n", "n", "n", "n", "n"], FAKE_CAPS="1")
        self.assertEqual(code, 0, out)
        self.assertIn("Update NPU hand tracking (ft-npud) to this version's?", out)
        self.assertIn("npu/install.sh", self.steps())
        # no hand tracking, so no question: it needs hand tracking
        self.log.write_text("")
        code, out = self.run_install(["n", "n", "n", "n", "n", "n", "n"], FAKE_CAPS="1")
        self.assertEqual(code, 0, out)
        self.assertNotIn("NPU hand tracking?", out)
        self.assertIn("NPU hand tracking: skipped: it needs hand tracking.", out)
        # --no-npu with --yes, and hand tracking that fails to install takes no ft-npud
        for args, fail, want in ((["--yes", "--no-npu"], "", "skipped (--no-npu)"),
                                 (["--yes"], "hands/run.sh", "skipped: hand tracking didn't install")):
            self.log.write_text("")
            self.cached()
            code, out = self.run_install(args=args, FAKE_CAPS="1", FAKE_FAIL=fail)
            self.assertEqual(code, 0, out)
            self.assertNotIn("npu/install.sh", self.steps())
            self.assertIn("NPU hand tracking: " + want, out)
        # one that fails to install leaves hand tracking on the CPU, and the install goes on
        self.log.write_text("")
        self.cached()
        code, out = self.run_install(args=["--yes"], FAKE_CAPS="1", FAKE_FAIL="npu/install.sh")
        self.assertEqual(code, 0, out)
        self.assertIn("NPU hand tracking: not installed (above), so hand tracking uses the CPU", out)
        self.assertIn("== Done", out)
        # one in place that hasn't started yet (the DSP not ready) says so, not "not installed"
        self.log.write_text("")
        self.cached()
        code, out = self.run_install(args=["--yes"], FAKE_CAPS="1", FAKE_NOT_STARTED="npu/install.sh")
        self.assertEqual(code, 0, out)
        self.assertIn("NPU hand tracking: installed, but ft-npud hasn't started yet; it keeps trying", out)
        self.assertNotIn("NPU hand tracking: not installed", out)

    def test_a_quest_backbone_the_npu_cannot_serve_gets_frametops_model(self):
        self.release()
        self.cached()
        self.write(self.root / "npu/engine.sh", "#!/bin/bash\nprintf '%s\\n' --quest /q\n")
        code, out = self.run_install(args=["--yes"], FAKE_CAPS="1", FAKE_NO_QUEST="1")
        self.assertEqual(code, 0, out)
        npu = [s for s in self.log.read_text().splitlines() if s.startswith("STEP npu/install.sh")]
        self.assertEqual(npu, ["STEP npu/install.sh install --quest /q", "STEP npu/install.sh install"])
        self.assertIn("ft-npud can't take the Quest model's backbone (above): installing it with Frametop's model instead", out)
        self.assertIn("NPU hand tracking: on (ft-npud;", out)

    def test_camera_recording_is_offered_only_with_the_camera_module(self):
        self.release()
        self.cached()
        code, out = self.run_install(args=["--yes"])   # no module: nothing asked, nothing installed
        self.assertEqual(code, 0, out)
        self.assertNotIn(CAMERA, self.steps())
        self.assertIn("skipped: this headset has no Arcturus camera module", out)
        # with the module: asked with the rest, counted for the password, installed at its step
        self.log.write_text("")
        # voice, hands, Hand Recorder, gaze, Eye Recorder (the run above installed our eye tracker),
        # Together, Bluetooth, camera, restart
        code, out = self.run_install(["n", "n", "n", "n", "n", "n", "n", "y", "n"], FAKE_CAMERA="1")
        self.assertEqual(code, 0, out)
        self.assertEqual(len(PROMPT.findall(out)), 9, out)
        self.assert_questions_first(out)
        self.assertLess(out.index("Install the Bluetooth fixes?"), out.index("Install camera recording?"))
        self.assertIn("camera recording: file capabilities for its grabber", out)
        self.assertEqual(len(self.asked()), 1, self.entries())
        self.assertIn(f"STEP {CAMERA} install", self.entries())
        self.assertNotIn("camrec/build.sh", self.steps())   # a release brings ft-camgrab built

    def test_camera_recording_with_yes_no_camera_and_a_clone(self):
        self.release()
        code, out = self.run_install(args=["--yes"], FAKE_CAMERA="1")   # nothing cached
        self.assertEqual(code, 0, out)
        self.assertNotIn(CAMERA, self.steps())
        self.assertIn("--yes doesn't ask. Install it later with: camrec/install.sh", out)
        # a release whose ft-camgrab has its capabilities needs no password
        self.log.write_text("")
        code, out = self.run_install(args=["--yes", "--no-hands", "--no-eye-tracker"], FAKE_CAMERA="1", FAKE_CAPS="1")
        self.assertEqual(code, 0, out)
        self.assertIn(CAMERA, self.steps())
        self.assertEqual(self.sudo_calls(), [])
        for args, env, want in ((["--yes", "--no-camera"], {}, "skipped (--no-camera)"),
                                (["--yes"], {"FAKE_FAIL": CAMERA}, "camera recording: not installed (above)")):
            self.log.write_text("")
            self.cached()
            code, out = self.run_install(args=args, FAKE_CAMERA="1", **env)
            self.assertEqual(code, 0, out)
            self.assertIn(want, out)
            self.assertIn("== Done", out)
        # a clone builds ft-camgrab first, which clears its capabilities
        (self.root / ".frametop-release").unlink()
        self.log.write_text("")
        self.cached()
        code, out = self.run_install(args=["--yes"], FAKE_CAMERA="1", FAKE_CAPS="1")
        self.assertEqual(code, 0, out)
        steps = self.steps()
        self.assertLess(steps.index("camrec/build.sh"), steps.index(CAMERA))
        self.assertIn("-n -v", self.sudo_calls())

    def test_a_refused_password_skips_camera_recording(self):
        self.release()
        # every part no but the camera; no restart; go on without
        code, out = self.run_install(["n", "n", "n", "n", "n", "n", "y", "n", "y"], FAKE_CAMERA="1", FAKE_SUDO="deny")
        self.assertEqual(code, 0, out)
        self.assertNotIn(CAMERA, self.steps())
        self.assertIn("skipped: sudo didn't take the password. Install it later with: camrec/install.sh", out)

    def test_a_skipped_camera_recording_takes_another_folders_menu_entry(self):
        entry = self.home / ".local/share/applications/frametop-camrec.desktop"
        entry.parent.mkdir(parents=True)
        for exec_root, stays in (("/somewhere/else", False), (str(self.root), True)):
            entry.write_text(f"[Desktop Entry]\nExec={exec_root}/camrec/ft-camrec toggle\n")
            code, out = self.run_install(args=["--yes", "--no-camera"])
            self.assertEqual(code, 0, out)
            self.assertEqual(entry.exists(), stays, out)

    def handrec_entry(self, exec_root):
        entry = self.home / ".local/share/applications/frametop-handrec.desktop"
        entry.parent.mkdir(parents=True, exist_ok=True)
        entry.write_text(f"[Desktop Entry]\nExec={exec_root}/hands/rec/ft-handrec\n")
        return entry

    def test_the_hand_recorder_is_an_opt_in_of_its_own(self):
        """No to hand tracking asks for no password through the Hand Recorder: it's its own choice,
        no by default, and it doesn't need hand tracking."""
        self.release()
        # voice, hands, Hand Recorder (Enter), gaze, Together, Bluetooth, restart
        code, out = self.run_install(["n", "n", "", "n", "n", "n", "n"])
        self.assertEqual(code, 0, out)
        self.assertEqual(len(PROMPT.findall(out)), 7, out)
        self.assertRegex(out, r"Add the Hand Recorder to the app menu\?.*Needs your password \(sudo\).*\[y/N\]")
        self.assertNotIn("hands/rec/install.sh", self.steps())
        self.assertEqual(self.sudo_calls(), [])
        self.assertIn("the Hand Recorder (records your hands for Frametop's open hand dataset): skipped.", out)
        # picked without hand tracking: the password once, for its capabilities, then its step
        self.log.write_text("")
        code, out = self.run_install(["n", "n", "y", "n", "n", "n", "n"])
        self.assertEqual(code, 0, out)
        self.assertIn("the Hand Recorder: file capabilities for hand tracking's camera broker", out)
        self.assertEqual(len(self.asked()), 1, self.entries())
        self.assertIn("hands/rec/install.sh", self.steps())
        self.assertNotIn("hands/run.sh", self.steps())
        # with hand tracking, still no by default, and no password of its own
        self.log.write_text("")
        code, out = self.run_install(["n", "y", "n", "", "n", "n", "n", "n"], FAKE_CAPS="1")
        self.assertEqual(code, 0, out)
        self.assertRegex(out, r"Add the Hand Recorder to the app menu\? [^\n]*hand tracking\. \[y/N\]")
        self.assertNotIn("hands/rec/install.sh", self.steps())

    def test_yes_adds_the_hand_recorder_only_when_asked_to(self):
        self.release()
        self.cached()
        code, out = self.run_install(args=["--yes"])
        self.assertEqual(code, 0, out)
        self.assertIn("hands/run.sh", self.steps())
        self.assertNotIn("hands/rec/install.sh", self.steps())
        # --hand-recorder adds it, and --no-hands no longer leaves it out
        self.log.write_text("")
        self.cached()
        code, out = self.run_install(args=["--yes", "--no-hands", "--hand-recorder"])
        self.assertEqual(code, 0, out)
        self.assertNotIn("hands/run.sh", self.steps())
        self.assertIn("hands/rec/install.sh", self.steps())
        # nothing cached: --yes doesn't ask, so it's skipped, and nothing asks mid-install
        self.log.write_text("")
        code, out = self.run_install(args=["--yes", "--no-hands", "--hand-recorder"])
        self.assertEqual(code, 0, out)
        self.assertEqual(self.asked(), [])
        self.assertNotIn("hands/rec/install.sh", self.steps())
        self.assertIn("Hand Recorder (records your hands for Frametop's open hand dataset): skipped: it needs "
                      "your password (sudo), and --yes doesn't ask", out)

    def test_an_installed_hand_recorder_is_asked_about_not_renewed_unasked(self):
        self.release()
        entry = self.handrec_entry("/somewhere/else")
        # no hand tracking, and this release's ft-camd lacks its capabilities: Enter says no, asks
        # for no password, and takes out the entry that points into the other folder
        code, out = self.run_install(["n", "n", "", "n", "n", "n", "n"])
        self.assertEqual(code, 0, out)
        self.assertRegex(out, r"Keep the Hand Recorder, updated to this version\?.*Needs your password.*\[y/N\]")
        self.assertEqual(self.sudo_calls(), [])
        self.assertNotIn("hands/rec/install.sh", self.steps())
        self.assertFalse(entry.exists(), out)
        self.assertIn("taken out of the app menu. Add it again with: hands/rec/install.sh", out)
        # --yes that can't use sudo skips it: the entry from the other folder goes, as camera recording's does
        entry = self.handrec_entry("/somewhere/else")
        self.log.write_text("")
        code, out = self.run_install(args=["--yes"])
        self.assertEqual(code, 0, out)
        self.assertEqual(self.asked(), [])
        self.assertFalse(entry.exists(), out)
        self.assertIn("the Hand Recorder from another Frametop folder: its menu entry is removed", out)
        # needing no password, Enter keeps it, renewed at its step
        entry = self.handrec_entry("/somewhere/else")
        self.log.write_text("")
        code, out = self.run_install(["n", "n", "", "n", "n", "n", "n"], FAKE_CAPS="1")
        self.assertEqual(code, 0, out)
        self.assertRegex(out, r"Keep the Hand Recorder, updated to this version\? [^\n]*stay\)\. \[Y/n\]")
        self.assertIn("hands/rec/install.sh", self.steps())
        self.assertEqual(self.sudo_calls(), [])
        # no to keeping one in this folder takes it out too
        entry = self.handrec_entry(self.root)
        self.log.write_text("")
        code, out = self.run_install(["n", "n", "n", "n", "n", "n", "n"], FAKE_CAPS="1")
        self.assertEqual(code, 0, out)
        self.assertFalse(entry.exists(), out)
        self.assertIn("Hand Recorder (records your hands for Frametop's open hand dataset): taken out of the app menu", out)
        self.assertEqual(self.sudo_calls(), [])
        # --no-hand-recorder keeps one already in this folder
        entry = self.handrec_entry(self.root)
        self.log.write_text("")
        code, out = self.run_install(args=["--yes", "--no-hand-recorder"])
        self.assertEqual(code, 0, out)
        self.assertTrue(entry.exists(), out)
        self.assertNotIn("hands/rec/install.sh", self.steps())

    def test_a_signal_still_ends_the_keep_alive(self):
        def stop_at_hands(p):
            deadline = time.monotonic() + 30
            while "STEP hands/run.sh install" not in self.log.read_text():
                self.assertLess(time.monotonic(), deadline, "hands/run.sh never ran")
                time.sleep(0.05)
            p.send_signal(signal.SIGTERM)
        code, out = self.run_install(["n", "y", "n", "n", "n", "n", "n"], during=stop_at_hands,
                                     FRAMETOP_SUDO_REFRESH="1", FAKE_STEP_SLEEP="2.5")
        self.assertEqual(code, 143, out)
        self.assertIn("Run the same command again", out)
        calls = self.sudo_calls()
        self.assertEqual(calls[-1], "-k", calls)
        time.sleep(2.5)
        self.assertEqual(self.sudo_calls(), calls, "the keep-alive outlived the install")


if __name__ == "__main__":
    unittest.main()
