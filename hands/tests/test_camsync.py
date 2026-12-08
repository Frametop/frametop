#!/usr/bin/env python3
"""Tests for hands/camsync.py: reading the upper cameras' state and each camera restart's cause
from XRService log lines (as they were on 2026-12-08), the watcher's decision with made-up
states, and the resync with a made-up host. Nothing here stops or starts anything.

  python3 hands/tests/test_camsync.py
"""
import os
import sys
import tempfile
import time
import unittest
import unittest.mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)
import camsync as cs  # noqa: E402
import handsrate as hr  # noqa: E402
from test_handsrate import FakeHost  # noqa: E402

D = "Tue Dec 08 2026 "
START = [D + "12:30:34.100000 INFO: XRService logging to /home/steamos/.local/share/Steam/logs/X.log"]
FIRST = [D + "12:30:39.359000 INFO: Set upper camera driver not in-sync",
         D + "12:30:39.498000 INFO: Sync done fully for cam upper_left",
         D + "12:30:39.499000 INFO: Set upper camera driver in-sync"]
TAKEN = [D + "13:10:49.543744 INFO: [ExternalCameraOwnership] External camera ownership requested",
         D + "13:10:49.543924 INFO: Restarting cameras from tracking thread",
         D + "13:10:49.544023 INFO: [DeckardCaptureSource] Closing tracking camera interfaces camerasToUse: 1111"]
BAD = [D + "13:10:50.297856 INFO: Set upper camera driver in-sync",
       D + "13:10:50.347348 INFO: Set upper camera driver not in-sync",
       D + "13:10:50.347383 INFO: No group write applied prior to this frame on cam:3. We will drop."]
GOOD = [D + "13:10:50.297856 INFO: Set upper camera driver not in-sync",
        D + "13:10:50.447348 INFO: Set upper camera driver in-sync"]
RETURNED = [D + "13:33:54.598510 INFO: [ExternalCameraOwnership] External camera ownership released",
            D + "13:33:54.598833 INFO: [DeckardCaptureSource] Closing tracking camera interfaces camerasToUse: 1111"]
CLOSE = [D + "13:40:00.000000 INFO: [DeckardCaptureSource] Closing tracking camera interfaces camerasToUse: 1111"]
EXIT = [D + "13:52:01.000000 INFO: Exiting XRService"]


def at(clock):
    """The epoch time of a clock time on the log's day."""
    return cs.stamp(D + clock + ".000000 INFO: x")[0]


def read(*parts):
    return cs.SyncState().feed_text("\n".join(line for part in parts for line in part))


class Log(unittest.TestCase):
    def test_a_start_is_in_step_once_it_has_held(self):
        st = read(START, FIRST)
        self.assertEqual(st.verdict(at("12:30:41"))["state"], "settling")
        v = st.verdict(at("12:30:50"))
        self.assertEqual((v["state"], v["cause"]), ("in", "start"))
        self.assertEqual(v["at"], at("12:30:34") + 0.1)

    def test_a_restart_that_comes_back_out_of_step(self):
        st = read(START, FIRST, TAKEN, BAD)
        self.assertEqual(st.verdict(at("13:10:51"))["state"], "settling")
        self.assertEqual(st.verdict(at("13:10:52"))["state"], "out")    # believed after 1.5 s: the wearer is told
        v = st.verdict(at("13:11:00"))
        self.assertEqual((v["state"], v["cause"]), ("out", "taken"))
        self.assertIn("13:10:49", v["text"])
        self.assertIn("took the colour cameras", v["text"])
        self.assertNotEqual(v["id"], read(START, FIRST).verdict(at("13:11:00"))["id"])

    def test_a_restart_that_comes_back_in_step(self):
        v = read(START, FIRST, TAKEN, GOOD, RETURNED, GOOD).verdict(at("13:40:00"))
        self.assertEqual((v["state"], v["cause"]), ("in", "returned"))

    def test_the_awake_flicker_of_an_out_of_step_pair_stays_out(self):
        flicker = [D + "13:20:00.261000 INFO: Set upper camera driver in-sync",
                   D + "13:20:00.286000 INFO: Set upper camera driver not in-sync"]
        st = read(START, FIRST, TAKEN, BAD, flicker)
        self.assertEqual(st.verdict(at("13:20:10"))["state"], "out")
        self.assertEqual(len(st.restarts), 2)

    def test_a_close_nobody_asked_for_and_two_closes_in_a_row(self):
        st = read(START, FIRST, CLOSE, [CLOSE[0].replace("13:40:00", "13:40:01")])
        self.assertEqual([r["cause"] for r in st.restarts], ["start", "other"])
        v = st.verdict(at("13:41:00"))
        self.assertEqual(v["state"], "unknown")
        self.assertIn("haven't streamed", v["text"])
        self.assertEqual(st.history(), [{"at": at("12:30:34") + 0.1, "cause": "start", "sync": "in"}])

    def test_an_old_ownership_line_is_not_the_cause(self):
        st = read(START, FIRST, TAKEN[:1], CLOSE)
        self.assertEqual(st.restarts[-1]["cause"], "other")

    def test_exit_and_a_new_instance(self):
        st = read(START, FIRST, TAKEN, BAD, EXIT)
        self.assertEqual(st.verdict(at("13:53:00"))["state"], "unknown")
        again = [line.replace("12:30:", "13:53:") for line in START + FIRST]
        for line in again:
            st.feed(line)
        v = st.verdict(at("13:54:00"))
        self.assertEqual((v["state"], v["cause"], len(st.restarts)), ("in", "start", 1))

    def test_quiet_counts_from_the_last_restart_or_state(self):
        st = read(START, FIRST)
        self.assertAlmostEqual(st.quiet(at("12:30:50")), 10.501, places=2)
        for line in TAKEN:
            st.feed(line)
        self.assertLess(st.quiet(at("13:10:50")), 1)
        self.assertEqual(cs.SyncState().quiet(5), 0.0)

    def test_lines_without_a_time_and_colours_are_read(self):
        st = cs.SyncState()
        st.feed("Set upper camera driver in-sync")
        self.assertEqual(st.restarts, [])
        st.feed("\x1b[32m" + FIRST[2] + "\x1b[0m\n")
        self.assertEqual(st.restarts[-1]["sync"], "in")

    def test_cause_text_names_camera_control_only_for_ownership(self):
        self.assertIn("Camera Control", cs.cause_text("taken", True))
        self.assertNotIn("Camera Control", cs.cause_text("taken", False))
        self.assertNotIn("Camera Control", cs.cause_text("other", True))

    def test_camera_control_is_found_by_name(self):
        with tempfile.TemporaryDirectory() as proc:
            os.makedirs(os.path.join(proc, "12"))
            with open(os.path.join(proc, "12", "comm"), "w") as f:
                f.write("bash\n")
            self.assertFalse(cs.camera_control_runs(proc))
            os.makedirs(os.path.join(proc, "13"))
            with open(os.path.join(proc, "13", "comm"), "w") as f:
                f.write(cs.CAMERA_CONTROL + "\n")
            self.assertTrue(cs.camera_control_runs(proc))
        self.assertFalse(cs.camera_control_runs(os.path.join(proc, "gone")))

    def test_status_of_a_log_file(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "x.log")
            with open(path, "w") as f:
                f.write("\n".join(START + FIRST + TAKEN + BAD) + "\n")
            st = cs.status(path, at("13:30:00"))
            self.assertEqual((st["state"], [r["sync"] for r in st["restarts"]]), ("out", ["in", "out"]))
            self.assertEqual(cs.status(os.path.join(tmp, "none.log"))["state"], "unknown")


OUT = {"state": "out", "id": "1@2", "at": 0.0, "cause": "taken", "text": ""}
IN = dict(OUT, state="in")
OFF_HEAD = {"steamvr": True, "worn": False, "camd": True, "camera_control": False}
WORN = dict(OFF_HEAD, worn=True)
CONF = dict(cs.DEFAULTS)
OFF_ONLY = dict(CONF, CAMWATCH_RESYNC_WORN="0")   # the repair only with the headset off


def kinds(acts):
    return [k for k, _ in acts]


class Decide(unittest.TestCase):
    def setUp(self):
        self.mem = cs.new_memory()

    def d(self, now, verdict, env, conf=CONF):
        return cs.decide(now, verdict, env, self.mem, conf)

    def test_each_restart_is_logged_once_with_ft_camd(self):
        acts = self.d(0, IN, OFF_HEAD)
        self.assertEqual(kinds(acts), ["log"])
        self.assertIn("upper pair in step; ft-camd running", acts[0][1])
        self.assertEqual(self.d(2, IN, OFF_HEAD), [])
        acts = self.d(4, dict(IN, id="1@9"), dict(OFF_HEAD, camd=False))
        self.assertIn("ft-camd not running", acts[0][1])

    def test_nothing_while_settling_or_unknown(self):
        self.assertEqual(self.d(0, dict(OUT, state="settling"), {}), [])
        self.assertEqual(self.d(0, dict(OUT, state="unknown", id=""), {}), [])

    def test_switched_off_for_the_wearer_it_is_told_once_and_never_resynced_while_worn(self):
        acts = self.d(0, OUT, WORN, OFF_ONLY)
        self.assertEqual(kinds(acts), ["log", "notify-sync", "view", "log"])
        self.assertIn("OUT OF STEP", acts[0][1])
        self.assertEqual(acts[2][1], (cs.VIEW_OUT_S,) + cs.VIEW_OUT)   # in their view too: no popup to miss
        self.assertIn("worn", acts[3][1])
        for now in (2, 100, 10000):
            self.assertEqual(self.d(now, OUT, WORN, OFF_ONLY), [])

    def test_resync_once_after_the_headset_stays_off(self):
        d = lambda now, env: self.d(now, OUT, env, OFF_ONLY)   # noqa: E731
        d(0, WORN)
        self.assertEqual(kinds(d(10, OFF_HEAD)), ["log"])      # waiting
        self.assertEqual(d(20, OFF_HEAD), [])
        self.assertEqual(d(25, WORN)[0][1][:9], "no resync")   # put on again: the wait starts over
        self.assertEqual(kinds(d(30, OFF_HEAD)), ["log"])
        self.assertEqual(kinds(d(49, OFF_HEAD)), [])
        self.assertEqual(kinds(d(50, OFF_HEAD)), ["log", "resync"])
        self.assertEqual(kinds(d(52, OFF_HEAD)), ["log"])      # once for this restart
        self.assertEqual(d(54, OFF_HEAD), [])

    def test_the_wearer_is_warned_and_then_it_is_repaired_on_their_head(self):
        acts = self.d(0, OUT, WORN)
        self.assertEqual(kinds(acts), ["log", "notify-resync", "view", "log"])   # the warning, not "go to Settings"
        seconds, title, detail = acts[2][1]                              # and in their view until the repair's own
        self.assertEqual((seconds, title), (5 + cs.VIEW_WARN_EXTRA_S, "Tracking cameras out of step"))
        self.assertIn("Repairing in 5 s", detail)
        self.assertIn("resyncing in 5 s", acts[3][1])
        self.assertEqual(self.d(2, OUT, WORN), [])                       # time to read it
        self.assertEqual(self.d(4, OUT, WORN), [])
        acts = self.d(6, OUT, WORN)
        self.assertEqual(kinds(acts), ["log", "resync"])
        self.assertIn("worn: about 15 s without head tracking", acts[0][1])
        self.assertEqual(kinds(self.d(8, OUT, WORN)), ["log"])           # once for this restart
        self.assertEqual(self.d(10, OUT, WORN), [])
        other = dict(OUT, id="1@7")                                      # knocked out again a minute later
        acts = self.d(60, other, WORN)
        self.assertEqual(kinds(acts), ["log", "notify-sync", "view", "log"])     # told, and left for the cooldown
        self.assertIn("cooldown", acts[3][1])
        self.assertEqual(kinds(self.d(6 + 300, other, WORN)), ["notify-resync", "view", "log"])
        self.assertEqual(kinds(self.d(6 + 306, other, WORN)), ["log", "resync"])

    def test_a_wearer_whose_head_tracking_is_gone_already_is_repaired_at_once(self):
        lost = dict(WORN, head_lost=True)                                # SteamVR's dummy universe: screens out of view
        acts = self.d(0, OUT, lost)
        self.assertEqual(kinds(acts), ["log", "notify-resync", "log", "resync"])   # no "in 5 s", no wait in the dark
        self.assertIn("head tracking is gone already: no wait", acts[2][1])
        self.assertEqual(kinds(self.d(2, OUT, lost)), ["log"])           # once for this restart
        self.assertEqual(self.d(4, OUT, lost), [])

    def test_head_tracking_lost_during_the_warning_ends_the_wait(self):
        self.assertEqual(kinds(self.d(0, OUT, WORN)), ["log", "notify-resync", "view", "log"])
        self.assertEqual(kinds(self.d(2, OUT, dict(WORN, head_lost=True))), ["log", "resync"])

    def test_lost_head_tracking_changes_nothing_off_the_head_in_a_game_or_switched_off(self):
        self.assertEqual(kinds(self.d(0, OUT, dict(OFF_HEAD, head_lost=True))), ["log", "notify-sync", "log"])
        self.mem = cs.new_memory()
        game = dict(WORN, head_lost=True, vr_apps=["AppId=438100"])
        self.assertEqual(kinds(self.d(0, OUT, game)), ["log", "notify-sync", "view", "log"])
        self.mem = cs.new_memory()
        self.assertEqual(kinds(self.d(0, OUT, dict(WORN, head_lost=True), OFF_ONLY)), ["log", "notify-sync", "view", "log"])

    def test_taken_off_after_the_warning_it_waits_and_warns_again_when_put_back_on(self):
        self.d(0, OUT, WORN)
        acts = self.d(2, OUT, OFF_HEAD)                                  # off: the usual wait, no repair yet
        self.assertEqual(kinds(acts), ["view", "log"])
        self.assertIsNone(acts[0][1])                                    # and "Repairing in 5 s" leaves the view
        self.assertEqual(self.mem["warned"], {})
        self.assertEqual(self.d(4, OUT, OFF_HEAD), [])
        acts = self.d(10, OUT, WORN)                                     # back on: told again, and time to read
        self.assertEqual(kinds(acts), ["notify-resync", "view", "log"])
        self.assertEqual(self.d(12, OUT, WORN), [])
        self.assertEqual(kinds(self.d(15, OUT, WORN)), ["log", "resync"])

    def test_no_repair_on_the_head_while_a_game_runs(self):
        game = dict(WORN, vr_apps=["AppId=438100"])
        acts = self.d(0, OUT, game)
        self.assertEqual(kinds(acts), ["log", "notify-sync", "view", "log"])
        self.assertIn("AppId=438100", acts[3][1])
        self.assertEqual(self.d(500, OUT, game), [])
        self.assertEqual(kinds(self.d(502, OUT, WORN)), ["notify-resync", "view", "log"])   # the game over
        self.assertEqual(kinds(self.d(508, OUT, WORN)), ["log", "resync"])

    def test_no_warning_to_post_still_gives_the_wait(self):
        quiet = dict(CONF, CAMWATCH_NOTIFY="0", CAMWATCH_RESYNC_WARN_S="0")
        self.assertEqual(kinds(self.d(0, OUT, WORN, quiet)), ["log", "view", "log"])   # in their view whatever: nobody
        # loses their head unwarned
        self.assertEqual(kinds(self.d(2, OUT, WORN, quiet)), ["log", "resync"])

    def test_cooldown_between_resyncs(self):
        self.d(0, OUT, OFF_HEAD)
        self.assertIn("resync", kinds(self.d(20, OUT, OFF_HEAD)))
        other = dict(OUT, id="1@7")
        acts = self.d(60, other, OFF_HEAD)
        self.assertNotIn("resync", kinds(acts))
        self.assertIn("cooldown", acts[-1][1])
        self.assertIn("resync", kinds(self.d(20 + 300, other, OFF_HEAD)))

    def test_switched_off_no_steamvr_and_no_notification(self):
        acts = self.d(0, OUT, OFF_HEAD, dict(CONF, CAMWATCH_RESYNC="0", CAMWATCH_NOTIFY="0"))
        self.assertEqual(kinds(acts), ["log", "log"])
        self.assertNotIn("resync", kinds(self.d(100, OUT, OFF_HEAD, dict(CONF, CAMWATCH_RESYNC="0"))))
        self.mem = cs.new_memory()
        self.d(0, OUT, dict(OFF_HEAD, steamvr=False))
        self.assertNotIn("resync", kinds(self.d(100, OUT, dict(OFF_HEAD, steamvr=False))))

    def test_back_in_step_ends_the_wait(self):
        self.d(0, OUT, OFF_HEAD)
        self.d(10, dict(IN, id="1@7"), OFF_HEAD)
        self.assertIsNone(self.mem["idle_since"])

    def test_a_setting_that_is_no_number_takes_the_default(self):
        self.assertEqual(cs.number({"CAMWATCH_RESYNC_IDLE_S": "soon"}, "CAMWATCH_RESYNC_IDLE_S"), 20.0)


class Reader:
    """The log as resync reads it: one SyncState per look, the last from then on."""

    def __init__(self, *states):
        self.states = list(states)

    def __call__(self):
        return self.states.pop(0) if len(self.states) > 1 else self.states[0]


def settled(*parts, quiet=cs.QUIET_S + 1):
    """A log read QUIET seconds after its last camera line."""
    st = read(*parts)
    last = max(max(r["at"], r["sync_at"]) for r in st.restarts)
    st.verdict = lambda now=None, _v=st.verdict: _v(last + quiet)
    st.quiet = lambda now=None: quiet
    return st


class Resync(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.conf = os.path.join(self.tmp.name, "frametop.conf")

    def tearDown(self):
        self.tmp.cleanup()

    def run_it(self, host, *states):
        return cs.resync(host, Reader(*states), hr, self.conf)

    def test_tracking_stops_first_and_starts_once_the_cameras_are_in_step(self):
        host = FakeHost({41}, {41}, {52}, ring=(True,))
        ok, text = self.run_it(host, None, read(START), settled(START, FIRST))
        self.assertIs(ok, True)
        self.assertIn("in step", text)
        self.assertEqual(host.calls[:3], ["running_tracking", ("stop_tracking", list(hr.TRACKING_UNITS)),
                                          ("stop", [41])])
        waits = host.calls.index(("start_tracking", [hr.CAMD_UNIT]))
        self.assertEqual(host.calls[3:waits].count("wait"), 2 + 3)   # the new XRService, then three looks
        self.assertEqual(host.calls[-1], ("start_tracking", [hr.HANDS_UNIT]))
        self.assertEqual(host.told, 1)

    def test_it_waits_for_the_cameras_to_be_left_alone(self):
        host = FakeHost({41}, {52})
        busy = settled(START, FIRST, quiet=6)
        ok, _ = self.run_it(host, busy, busy, settled(START, FIRST))
        self.assertIs(ok, True)
        self.assertEqual(host.calls.count("wait"), 1 + 3)

    def test_still_out_of_step_says_so_and_starts_tracking(self):
        host = FakeHost({41}, {52})
        with unittest.mock.patch.object(cs, "SETTLE_WAIT", 3.0):
            ok, text = self.run_it(host, settled(START, FIRST, TAKEN, BAD))
        self.assertIs(ok, False)
        self.assertIn("out of step", text)
        self.assertIn(("start_tracking", [hr.HANDS_UNIT]), host.calls)

    def test_with_the_headset_off_tracking_starts_again_at_once(self):
        host = FakeHost({41}, set())
        with unittest.mock.patch.object(hr, "RESTART_WAIT", 0.6):
            ok, text = cs.resync(host, Reader(None), hr, self.conf)
        self.assertIsNone(ok)
        self.assertIn("next worn", text)
        self.assertEqual(host.calls[-1], ("start_tracking", list(hr.TRACKING_UNITS)))

    def test_no_xrservice_changes_nothing(self):
        host = FakeHost()
        ok, _ = self.run_it(host, None)
        self.assertIsNone(ok)
        self.assertEqual(host.calls, [])

    def test_tracking_that_cannot_be_stopped_or_queried_changes_nothing(self):
        host = FakeHost({41}, stop_units="busy")
        self.assertEqual(self.run_it(host, None)[0], False)
        self.assertNotIn(("stop", [41]), host.calls)
        host = FakeHost({41}, querying="no bus")
        self.assertEqual(self.run_it(host, None)[0], False)
        self.assertEqual(host.calls, ["running_tracking"])

    def test_an_xrservice_that_cannot_be_stopped_starts_tracking_again(self):
        host = FakeHost({41}, stopping="not permitted")
        ok, text = self.run_it(host, None)
        self.assertIs(ok, False)
        self.assertIn("not permitted", text)
        self.assertEqual(host.calls[-1], ("start_tracking", list(hr.TRACKING_UNITS)))

    def test_no_hand_tracking_running_leaves_it_stopped(self):
        host = FakeHost({41}, {52}, running=())
        ok, _ = self.run_it(host, settled(START, FIRST))
        self.assertIs(ok, True)
        self.assertFalse([c for c in host.calls if c[0] in ("stop_tracking", "start_tracking")])


class Clock(unittest.TestCase):
    def test_stamp_reads_local_time(self):
        t, text = cs.stamp(D + "13:10:49.543744 INFO: Set upper camera driver in-sync")
        self.assertEqual(time.strftime("%Y-%m-%d %H:%M:%S", time.localtime(t)), "2026-12-08 13:10:49")
        self.assertAlmostEqual(t % 1, 0.543744, places=5)
        self.assertEqual(text, "Set upper camera driver in-sync")
        self.assertIsNone(cs.stamp("no time here"))
        self.assertIsNone(cs.stamp("Tue Xyz 08 2026 13:10:49.5 INFO: x"))


if __name__ == "__main__":
    unittest.main()
