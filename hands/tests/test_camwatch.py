#!/usr/bin/env python3
"""Tests for hands/ft-camwatch: its decision logic with made-up inputs (worn or not, VR apps,
remote viewers, cooldown, once per failure), following a growing log, and its settings. It
never notifies or restarts anything here.

  python3 hands/tests/test_camwatch.py
"""
import importlib.machinery
import importlib.util
import os
import shutil
import sys
import tempfile
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
HANDS = os.path.dirname(HERE)
sys.path.insert(0, HANDS)
sys.path.insert(0, HERE)
from test_camcheck import CLOSE, FAIL, GOOD_OPEN, RESUME, RESUME_OK, START  # noqa: E402

loader = importlib.machinery.SourceFileLoader("camwatch", os.path.join(HANDS, "ft-camwatch"))
spec = importlib.util.spec_from_loader("camwatch", loader)
cw = importlib.util.module_from_spec(spec)
loader.exec_module(cw)

ON = dict(cw.DEFAULTS, CAMWATCH_AUTO_RESTART="1", CAMWATCH_IDLE_S="60", CAMWATCH_COOLDOWN_MIN="30")
OFF = dict(cw.DEFAULTS)
IDLE = {"steamvr": True, "worn": False, "vr_apps": [], "remote": []}
WORN = dict(IDLE, worn=True)
F1, F2 = "a.log@17:02:47", "b.log@18:10:00"


def kinds(acts):
    return [k for k, _ in acts]


class Decide(unittest.TestCase):
    def setUp(self):
        self.mem = cw.new_memory()

    def d(self, now, failure, env=IDLE, conf=ON):
        return cw.decide(now, failure, env, self.mem, conf)

    def test_nothing_wrong(self):
        self.assertEqual(self.d(0, "", {}), [])
        self.assertEqual(self.mem["pending"], "")

    def test_notify_once(self):
        acts = self.d(0, F1, WORN, OFF)
        self.assertEqual(kinds(acts), ["log", "notify", "log"])
        self.assertIn("CAMWATCH_AUTO_RESTART=1", acts[2][1])
        self.assertEqual(self.d(2, F1, WORN, OFF), [])          # same failure, same reason: quiet
        self.assertEqual(self.d(4, F1, IDLE, OFF), [])          # off: never restarts, whatever the state
        self.assertEqual(self.d(1000, F1, IDLE, OFF), [])

    def test_notify_off(self):
        acts = self.d(0, F1, WORN, dict(OFF, CAMWATCH_NOTIFY="0"))
        self.assertNotIn("notify", kinds(acts))

    def test_never_while_worn(self):
        self.d(0, F1, WORN)
        for t in range(2, 4000, 2):
            self.assertNotIn("restart", kinds(self.d(t, F1, WORN)))
        self.assertIn("worn", self.mem["why"])

    def test_restart_after_idle_then_once(self):
        self.d(0, F1, WORN)
        self.assertNotIn("restart", kinds(self.d(10, F1, IDLE)))   # just taken off: wait
        self.assertIn("waiting", self.mem["why"])
        self.assertNotIn("restart", kinds(self.d(69, F1, IDLE)))
        acts = self.d(70, F1, IDLE)
        self.assertEqual(kinds(acts), ["log", "restart"])
        self.assertEqual(acts[1][1], F1)
        # the same failure again (the new XRService hasn't logged yet, or failed the same way)
        acts = self.d(72, F1, IDLE)
        self.assertNotIn("restart", kinds(acts))
        self.assertIn("restart the headset", self.mem["why"])
        for t in range(74, 10000, 500):
            self.assertNotIn("restart", kinds(self.d(t, F1, IDLE)))

    def test_put_on_resets_the_wait(self):
        self.d(0, F1, IDLE)
        self.d(50, F1, WORN)                                        # back on at 50 s
        self.assertNotIn("restart", kinds(self.d(70, F1, IDLE)))   # off again: the 60 s start over
        self.assertNotIn("restart", kinds(self.d(129, F1, IDLE)))
        self.assertIn("restart", kinds(self.d(131, F1, IDLE)))

    def test_cooldown(self):
        self.d(0, F1, IDLE)
        self.assertIn("restart", kinds(self.d(60, F1, IDLE)))
        # The restart's new XRService fails too: a new failure, but within the cooldown.
        self.d(90, "", IDLE)
        acts = self.d(120, F2, IDLE)
        self.assertIn("notify", kinds(acts))
        self.assertNotIn("restart", kinds(acts))
        self.assertNotIn("restart", kinds(self.d(60 + 30 * 60 - 2, F2, IDLE)))
        self.assertIn("cooldown", self.mem["why"])
        self.assertIn("restart", kinds(self.d(60 + 30 * 60, F2, IDLE)))

    def test_vr_app_remote_and_no_steamvr(self):
        for env, word in ((dict(IDLE, vr_apps=["AppId=450390"]), "VR app"),
                          (dict(IDLE, remote=["0A00000B:D2F0"]), "remote desktop"),
                          (dict(IDLE, steamvr=False), "SteamVR isn't running")):
            with self.subTest(word=word):
                self.mem = cw.new_memory()
                for t in range(0, 600, 2):
                    self.assertNotIn("restart", kinds(self.d(t, F1, env)))
                self.assertIn(word, self.mem["why"])
                # once it's gone (and the headset still off), the restart happens
                self.assertIn("restart", kinds(self.d(600, F1, IDLE)))

    def test_resolved(self):
        self.d(0, F1, WORN)
        acts = self.d(10, "", {})
        self.assertEqual(kinds(acts), ["log"])
        self.assertIn("no longer current", acts[0][1])
        self.assertEqual(self.mem["pending"], "")
        self.assertEqual(self.d(12, "", {}), [])

    def test_memory_round_trip(self):
        tmp = tempfile.mkdtemp(prefix="camwatch-test-")
        try:
            path = os.path.join(tmp, "state", "camwatch.json")
            self.d(0, F1, IDLE)
            self.d(60, F1, IDLE)
            cw.save_memory(self.mem, path)
            mem = cw.load_memory(path)
            self.assertEqual(mem["restarted"], {F1: 60})
            self.assertEqual(mem["notified"], [F1])
            # the watcher restarted: the same failure neither notifies nor restarts again
            acts = cw.decide(200, F1, IDLE, mem, ON)
            self.assertNotIn("notify", kinds(acts))
            self.assertNotIn("restart", kinds(acts))
            self.assertEqual(cw.load_memory(os.path.join(tmp, "missing.json"))["restarted"], {})
        finally:
            shutil.rmtree(tmp, ignore_errors=True)


class Follow(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="camwatch-follow-")

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def test_growing_log(self):
        path = os.path.join(self.tmp, "x.log")
        f = cw.Follower(path)
        text = "\n".join(START + GOOD_OPEN) + "\n"
        with open(path, "w") as out:
            out.write(text)
        self.assertEqual(cw.current_failure(f.poll()), "")
        self.assertEqual(f.state.verdict()[0], "ok")
        # half a line, then the rest: read as one line
        more = "\n".join(CLOSE + RESUME + FAIL) + "\n"
        cut = more.index("Failed to load VCINT") + 5
        with open(path, "a") as out:
            out.write(more[:cut])
        self.assertEqual(cw.current_failure(f.poll()), "")
        with open(path, "a") as out:
            out.write(more[cut:])
        self.assertTrue(cw.current_failure(f.poll()).endswith("@11:30:01"))
        self.assertEqual(cw.current_failure(f.state, steamvr_running=False), "")
        with open(path, "a") as out:
            out.write("\n".join(CLOSE + RESUME_OK) + "\n")
        self.assertEqual(cw.current_failure(f.poll()), "")

    def test_new_log_starts_afresh(self):
        a, b = os.path.join(self.tmp, "a.log"), os.path.join(self.tmp, "b.log")
        with open(a, "w") as out:
            out.write("\n".join(START + GOOD_OPEN + CLOSE + RESUME + FAIL) + "\n")
        f = cw.Follower(a)
        self.assertTrue(cw.current_failure(f.poll()))
        with open(b, "w") as out:
            out.write("\n".join(START + GOOD_OPEN) + "\n")
        f.fixed = b   # as when xrservice.txt points at a new XRService's log
        self.assertEqual(cw.current_failure(f.poll()), "")
        self.assertEqual(f.path, b)


class Sync(unittest.TestCase):
    """The upper cameras' step (hands/camsync.py) through the watcher: read from the followed
    log, decided with the settings, and remembered."""

    D = "Tue Dec 08 2026 "
    OUT = [D + "13:10:49.543744 INFO: [ExternalCameraOwnership] External camera ownership requested",
           D + "13:10:49.544023 INFO: [DeckardCaptureSource] Closing tracking camera interfaces camerasToUse: 1111",
           D + "13:10:50.297856 INFO: Set upper camera driver in-sync",
           D + "13:10:50.347348 INFO: Set upper camera driver not in-sync"]

    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="camwatch-sync-")
        self.path = os.path.join(self.tmp, "x.log")
        with open(self.path, "w") as out:
            out.write("\n".join(START + GOOD_OPEN + self.OUT) + "\n")
        self.now = cw.camsync.stamp(self.D + "13:11:30.000000 INFO: x")[0]

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def acts(self, follower, mem, env, now=None):
        with mock.patch.object(cw, "sync_environment", lambda conf: env):
            return cw.sync_acts(follower, mem, dict(cw.DEFAULTS), self.now if now is None else now)

    def test_out_of_step_is_logged_told_and_resynced_off_the_head(self):
        f, mem = cw.Follower(self.path), cw.new_memory()
        self.assertEqual(cw.sync_acts(f, mem, cw.DEFAULTS)[0], [])   # nothing read yet
        f.poll()
        env = {"steamvr": True, "worn": False, "camd": True, "camera_control": True}
        acts, verdict, _ = self.acts(f, mem, env)
        self.assertEqual(verdict["state"], "out")
        self.assertEqual(kinds(acts), ["log", "notify-sync", "log"])
        self.assertIn("Camera Control", acts[0][1])
        self.assertIn("ft-camd running", acts[0][1])
        acts, _, _ = self.acts(f, mem, env, self.now + 20)
        self.assertEqual(kinds(acts), ["log", "resync"])

    def test_on_the_head_the_wearer_is_warned_then_it_is_resynced(self):
        f, mem = cw.Follower(self.path), cw.new_memory()
        f.poll()
        env = {"steamvr": True, "worn": True, "camd": True, "camera_control": True, "vr_apps": []}
        self.assertEqual(kinds(self.acts(f, mem, env)[0]), ["log", "notify-resync", "view", "log"])
        self.assertEqual(self.acts(f, mem, env, self.now + 2)[0], [])
        self.assertEqual(kinds(self.acts(f, mem, env, self.now + 6)[0]), ["log", "resync"])

    def test_the_environment_names_running_games_unless_the_wearer_is_left_alone(self):
        with mock.patch.object(cw, "vr_apps", lambda ignore: ["AppId=1", ignore]), \
                mock.patch.object(cw, "headset_worn", lambda: True), \
                mock.patch.object(cw.camcheck, "xrservice_pid", lambda: 7):
            env = cw.sync_environment(dict(cw.DEFAULTS, CAMWATCH_IGNORE_APPIDS="250820, 9"))
            self.assertEqual(env["vr_apps"], ["AppId=1", ("250820", "9")])
            self.assertEqual((env["steamvr"], env["worn"]), (True, True))
            self.assertEqual(cw.sync_environment(dict(cw.DEFAULTS, CAMWATCH_RESYNC_WORN="0"))["vr_apps"], [])

    def test_lost_head_tracking_is_steamvrs_temporary_universe_as_ft_screens_tells_it(self):
        for reply, lost in (("ok 424242 temporary", True), ("ok 5216007261826761865 room", False),
                            ("ok 7 unknown", False), ("error no VR", False), (None, False)):
            with mock.patch("ftipc.ask", lambda to, text, timeout, reply=reply: reply), \
                    mock.patch.object(cw, "vr_apps", lambda ignore: []), \
                    mock.patch.object(cw.camcheck, "xrservice_pid", lambda: 7):
                self.assertEqual(cw.head_lost(), lost, reply)
                with mock.patch.object(cw, "headset_worn", lambda: True):
                    self.assertEqual(cw.sync_environment(dict(cw.DEFAULTS))["head_lost"], lost, reply)
                    self.assertFalse(cw.sync_environment(dict(cw.DEFAULTS, CAMWATCH_RESYNC_WORN="0"))["head_lost"])
                with mock.patch.object(cw, "headset_worn", lambda: False):   # nobody to keep in the dark
                    self.assertFalse(cw.sync_environment(dict(cw.DEFAULTS))["head_lost"])

    def test_in_step_looks_at_the_environment_once(self):
        with open(self.path, "a") as out:
            out.write(self.D + "13:10:50.500000 INFO: Set upper camera driver in-sync\n")
        f, mem, looks = cw.Follower(self.path), cw.new_memory(), []
        f.poll()
        with mock.patch.object(cw, "sync_environment", lambda conf: looks.append(1) or {"camd": False}):
            first = cw.sync_acts(f, mem, cw.DEFAULTS, self.now)[0]
            again = cw.sync_acts(f, mem, cw.DEFAULTS, self.now + 2)[0]
        self.assertEqual((kinds(first), again, len(looks)), (["log"], [], 1))
        self.assertIn("in step; ft-camd not running", first[0][1])

    def test_a_notice_in_view_is_one_question_to_ft_screens(self):
        asked = []
        with mock.patch("ftipc.exchange", lambda to, text, timeout: asked.append((to, text)) or ("ok", "")):
            self.assertTrue(cw.view((10.0, "Tracking cameras out of step", "Repairing in 5 s")))
            self.assertTrue(cw.view(None))
        self.assertEqual(asked, [("ft_screens", "notice 10 Tracking cameras out of step|Repairing in 5 s"),
                                 ("ft_screens", "notice off")])
        with mock.patch("ftipc.exchange", lambda to, text, timeout: (None, "nobody")):   # no Frametop desktop
            self.assertFalse(cw.view((6, "Title", "")))

    def test_a_resync_says_in_view_that_it_runs_and_how_it_ended(self):
        cs = cw.camsync
        for ok, last in ((True, (cs.VIEW_DONE_S,) + cs.VIEW_DONE), (False, (cs.VIEW_FAILED_S,) + cs.VIEW_FAILED),
                         (None, None)):    # the headset off, SteamVR's cameras start later: the notice goes
            with mock.patch.object(cw, "view") as view, \
                    mock.patch.object(cs, "resync", lambda host, read, rate: (ok, "said")):
                self.assertEqual(cw.resync(), (ok, "said"))
            self.assertEqual([c[0][0] for c in view.call_args_list], [(cs.VIEW_REPAIRING_S,) + cs.VIEW_REPAIRING, last])

    def test_dry_acts_do_nothing_and_memory_keeps_what_was_tried(self):
        with mock.patch.object(cw, "resync") as resync, mock.patch.object(cw, "notify") as notify:
            self.assertTrue(cw.act([("notify-sync", "why"), ("resync", "1@2")], True))
            resync.assert_not_called()
            notify.assert_not_called()
            cw.act([("notify-sync", "why"), ("resync", "1@2")], False)
            resync.assert_called_once()
            self.assertIn("why", notify.call_args[0][1])
            with mock.patch.object(cw, "view") as view:
                self.assertFalse(cw.act([("view", (10, "Title", "detail")), ("view", None)], True))
                view.assert_not_called()
                cw.act([("view", (10, "Title", "detail")), ("view", None)], False)
                self.assertEqual([c[0][0] for c in view.call_args_list], [(10, "Title", "detail"), None])
            self.assertTrue(cw.act([("notify-resync", "the light changed")], False))   # the wearer's warning
            self.assertEqual(notify.call_args[0][0], cw.camsync.WORN_TITLE)
            self.assertIn("the light changed", notify.call_args[0][1])
            self.assertIn("15 seconds", notify.call_args[0][1])
        mem, path = cw.new_memory(), os.path.join(self.tmp, "state", "camwatch.json")
        mem["sync"].update(notified=["1@2"], tried={"1@2": 50.0}, last=50.0, idle_since=3.0)
        cw.save_memory(mem, path)
        back = cw.load_memory(path)["sync"]
        self.assertEqual((back["notified"], back["tried"], back["last"], back["idle_since"]),
                         (["1@2"], {"1@2": 50.0}, 50.0, None))

    def test_resync_refuses_while_worn(self):
        with mock.patch.object(cw, "headset_worn", lambda: True), mock.patch.object(cw, "resync") as resync:
            self.assertEqual(cw.main(["--resync"]), 1)
            resync.assert_not_called()
            resync.return_value = (True, "in step")
            self.assertEqual(cw.main(["--resync", "--worn-ok"]), 0)
            resync.return_value = (False, "no")
            self.assertEqual(cw.main(["--resync", "--worn-ok"]), 1)


class Settings(unittest.TestCase):
    def test_read_conf(self):
        tmp = tempfile.mkdtemp(prefix="camwatch-conf-")
        try:
            path = os.path.join(tmp, "frametop.conf")
            with open(path, "w") as f:
                f.write("# Frametop\nREMOTE=1   # comment\nCAMWATCH_AUTO_RESTART=1\nCAMWATCH_IDLE_S='90'\n"
                        "CAMWATCH_IGNORE_APPIDS=\"1, 2\"\nnot a setting\n")
            conf = cw.read_conf(path)
            self.assertEqual(conf["CAMWATCH_AUTO_RESTART"], "1")
            self.assertEqual(cw.conf_int(conf, "CAMWATCH_IDLE_S"), 90)
            self.assertEqual(conf["CAMWATCH_IGNORE_APPIDS"], "1, 2")
            self.assertEqual(cw.conf_int(conf, "CAMWATCH_COOLDOWN_MIN"), 30)   # the default
            self.assertEqual(cw.read_conf(os.path.join(tmp, "none"))["CAMWATCH_AUTO_RESTART"], "0")
            self.assertEqual(cw.conf_int({"CAMWATCH_IDLE_S": "soon"}, "CAMWATCH_IDLE_S"), 60)
        finally:
            shutil.rmtree(tmp, ignore_errors=True)

    def test_headset_worn(self):
        tmp = tempfile.mkdtemp(prefix="camwatch-bl-")
        orig = cw.process_running
        try:
            os.makedirs(os.path.join(tmp, "panel0"))
            bright = os.path.join(tmp, "panel0", "brightness")
            for value, compositor, worn in (("95", True, True), ("0", True, False), ("95", False, False)):
                with open(bright, "w") as f:
                    f.write(value + "\n")
                cw.process_running = lambda name, c=compositor: c and name == "vrcompositor"
                self.assertEqual(cw.headset_worn(tmp), worn, (value, compositor))
            self.assertFalse(cw.headset_worn(os.path.join(tmp, "none")))
        finally:
            cw.process_running = orig
            shutil.rmtree(tmp, ignore_errors=True)

    def test_remote_viewers(self):
        tmp = tempfile.mkdtemp(prefix="camwatch-tcp-")
        try:
            path = os.path.join(tmp, "tcp")
            with open(path, "w") as f:
                f.write("  sl  local_address rem_address   st tx_queue rx_queue\n"
                        "   0: 0100007F:170C 00000000:0000 0A 00000000:00000000\n"      # listening
                        "   1: 0B00640A:170C 0C00640A:D2F0 01 00000000:00000000\n"      # a viewer
                        "   2: 0B00640A:0016 0C00640A:D2F1 01 00000000:00000000\n")     # ssh
            self.assertEqual(cw.remote_viewers(5900, (path,)), ["0C00640A:D2F0"])
            self.assertEqual(cw.remote_viewers(5901, (path,)), [])
        finally:
            shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    unittest.main()
