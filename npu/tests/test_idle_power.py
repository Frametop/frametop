"""npu/app/npud/v30a_serve.py's Service, offline: HMX power is held only while a client is connected. The
self-test's hold is released before the first client, each client's session holds it before its HELLO (the
server's admit hook), and the session's end releases it, whether the client left, a reply dropped it, or it was
gone before its HELLO. A hold that finds the gate busy turns the client away; a release that couldn't claim the
gate keeps the hold for the next try; one that poisoned the session raises and leaves nothing for the teardown to
release again. A request that fails without harming the session is answered BAD and the daemon serves on; the
needs-reboot marker and the serving loop's real-time priority."""
import os
import pathlib
import sys
import tempfile
import types
import unittest

NPUD = pathlib.Path(__file__).resolve().parents[1] / "app/npud"
sys.path.insert(0, str(NPUD))
import transport as T    # noqa: E402
import v30a_serve as V   # noqa: E402


class Busy(Exception):
    """framenpu's DeviceBusy: the operation gate wasn't free"""


class Dev:
    """device._hold_power and _release_power as the runner's hooks see them: a log of the calls. fail_release:
    'busy' (the claim timed out, nothing touched) or 'poisoned' (the power sequence failed: the session is)"""

    def __init__(self, calls, fail_release=None, fail_hold=None):
        self.calls, self.fail_release, self.fail_hold, self.n = calls, fail_release, fail_hold, 0
        self._transport = types.SimpleNamespace(poisoned=False)

    def _hold_power(self):
        if self.fail_hold == "busy" and self.n:     # main's hold for the self-test always works
            self.calls.append(("hold busy",))
            raise Busy("operation gate busy")
        if self.fail_hold == "poisoned" and self.n:
            self._transport.poisoned = True
            raise RuntimeError("held HMX power could not be recorded")
        self.n += 1
        self.calls.append(("hold", self.n))
        return self.n

    def _release_power(self, held):
        self.calls.append(("release", held))
        if self.fail_release == "busy":
            raise Busy("operation gate busy")
        if self.fail_release == "poisoned":
            self._transport.poisoned = True
            raise RuntimeError("held HMX power could not be released")


class Server:
    """the doorbell: wait() gives the events in order, then the daemon stops (as a signal while idle would). A
    'joined' runs the admit hook first, as transport.Server does before the HELLO: turned away, no event;
    'gone before hello' is admitted and then reported as 'left'"""

    def __init__(self, events, calls, replies=()):
        self.events, self.calls, self.replies = list(events), calls, list(replies)
        self.admit = None

    def listen(self):
        self.calls.append(("listen",))

    def wait(self):
        while True:
            if not self.events:
                raise V.Stop()
            ev = self.events.pop(0)
            if ev[0] in ("joined", "gone before hello"):
                if not self.admit():
                    self.calls.append(("turned away",))
                    continue
                if ev[0] == "gone before hello":
                    ev = ("left", None)
            self.calls.append(ev[:1])
            return ev

    def reply(self, b):
        return self.replies.pop(0)


def serve(events, replies=(), fail_release=None, fail_hold=None, crops=None):
    calls, logs = [], []
    runner = types.SimpleNamespace(dev=Dev(calls, fail_release, fail_hold), held_power=None)
    runner.held_power = runner.dev._hold_power()        # main's, for the self-test
    memory = types.SimpleNamespace(map=bytearray(T.SHM_BYTES))
    served = types.SimpleNamespace(gid=0)
    svc = V.Service(Server(events, calls, replies), memory, served, logs.append)
    if crops is not None:
        svc.crops = crops
    try:
        svc.serve(runner)
    except V.Stop:
        pass
    svc.logs = logs
    return calls, runner, svc


class IdlePower(unittest.TestCase):
    def test_off_before_the_first_client(self):
        calls, runner, _ = serve([])
        self.assertEqual(calls, [("hold", 1), ("release", 1), ("listen",)])
        self.assertIsNone(runner.held_power)

    def test_held_while_connected_off_between(self):
        calls, runner, _ = serve([("joined", None), ("left", None), ("joined", None), ("left", None)])
        self.assertEqual(calls, [("hold", 1), ("release", 1), ("listen",),
                                 ("hold", 2), ("joined",), ("left",), ("release", 2),
                                 ("hold", 3), ("joined",), ("left",), ("release", 3)])
        self.assertIsNone(runner.held_power)

    def test_still_held_while_a_client_is_connected(self):
        calls, runner, _ = serve([("joined", None)])
        self.assertEqual(calls[-2:], [("hold", 2), ("joined",)])
        self.assertEqual(runner.held_power, 2)      # main's teardown releases it

    def test_a_dropped_client_releases(self):
        # a malformed request whose BAD reply finds the client gone: wait() reports no 'left' for it
        calls, runner, svc = serve([("joined", None), ("request", b"\xff")], replies=[False])
        self.assertEqual(calls[-4:], [("hold", 2), ("joined",), ("request",), ("release", 2)])
        self.assertIsNone(runner.held_power)
        self.assertEqual(svc.stats["errors"], 1)

    def test_a_busy_gate_keeps_the_hold_for_the_next_try(self):
        calls, runner, svc = serve([("joined", None), ("left", None)], fail_release="busy")
        # the self-test's hold couldn't be released, so the client's session reuses it rather than holding twice
        self.assertEqual(calls, [("hold", 1), ("release", 1), ("listen",),
                                 ("joined",), ("left",), ("release", 1)])
        self.assertEqual(runner.held_power, 1)      # still owned: main's teardown releases it
        self.assertIn("client connected, HMX power held (0.0 ms)", svc.logs)
        self.assertIn("client left after 0 frames", svc.logs)

    def test_a_poisoned_release_raises_and_is_not_released_again(self):
        with self.assertRaises(RuntimeError):
            serve([], fail_release="poisoned")
        calls = []
        runner = types.SimpleNamespace(dev=Dev(calls, fail_release="poisoned"), held_power=7)
        svc = V.Service(Server([], calls), types.SimpleNamespace(map=bytearray(T.SHM_BYTES)),
                        types.SimpleNamespace(gid=0), lambda m: None)
        with self.assertRaises(RuntimeError):
            svc.release_power(runner)
        self.assertIsNone(runner.held_power)

    def test_power_is_held_before_the_hello(self):
        # admit runs inside the server's accept: the hold is in place when 'joined' comes back
        calls, runner, svc = serve([("joined", None)])
        self.assertLess(calls.index(("hold", 2)), calls.index(("joined",)))

    def test_gone_before_its_hello_releases(self):
        calls, runner, _ = serve([("gone before hello", None)])
        self.assertEqual(calls[-3:], [("hold", 2), ("left",), ("release", 2)])
        self.assertIsNone(runner.held_power)

    def test_a_busy_gate_at_the_hold_turns_the_client_away(self):
        calls, runner, svc = serve([("joined", None)], fail_hold="busy")
        self.assertEqual(calls[-2:], [("hold busy",), ("turned away",)])
        self.assertIsNone(runner.held_power)
        self.assertTrue(any(m.startswith("client turned away, HMX power not held") for m in svc.logs))

    def test_a_poisoned_hold_raises(self):
        with self.assertRaises(RuntimeError):
            serve([("joined", None)], fail_hold="poisoned")

    def test_a_refused_request_is_answered_bad_and_serving_goes_on(self):
        def crops(runner, crops, done=None):
            raise V.Refused("Mercury replay metadata or budget differs: a job over its budget")
        calls, runner, svc = serve([("joined", None), ("request", b"\x01"), ("request", b"\x01")],
                                   replies=[True, True], crops=crops)
        self.assertEqual(svc.stats["errors"], 2)
        self.assertEqual(calls[-2:], [("request",), ("request",)])
        self.assertEqual(runner.held_power, 2)      # still the client's: nothing ended its session
        self.assertTrue(any(m.startswith("request refused: Mercury replay") for m in svc.logs))

    def test_a_failure_in_a_poisoned_session_is_not_refused(self):
        def crops(runner, crops, done=None):
            runner.dev._transport.poisoned = True
            raise V.Refused("refused, but the session is gone")
        with self.assertRaises(V.Refused):
            serve([("joined", None), ("request", b"\x01")], replies=[True], crops=crops)

    def test_logs_say_when_power_is_on_and_off(self):
        _, _, svc = serve([("joined", None), ("left", None)])
        self.assertEqual(svc.logs[0], "HMX power off until a client connects")
        self.assertRegex(svc.logs[1], r"^client connected, HMX power held \(\d+\.\d ms\)$")
        self.assertEqual(svc.logs[2], "client left after 0 frames, HMX power off")


class NeedsReboot(unittest.TestCase):
    def test_the_marker_says_why(self):
        with tempfile.TemporaryDirectory() as d:
            marker, logs = pathlib.Path(d) / V.NEEDS_REBOOT, []
            V.needs_reboot(marker, "stock completion window expired after DSP completion", logs.append)
            text = marker.read_text()
            self.assertTrue(text.endswith(" stock completion window expired after DSP completion\n"), text)
            self.assertEqual(marker.stat().st_mode & 0o777, 0o644)
            self.assertIn("the DSP needs a reboot", logs[-1])

    def test_a_marker_it_cannot_write_is_logged(self):
        logs = []
        V.needs_reboot(pathlib.Path("/nonexistent/dir") / V.NEEDS_REBOOT, "why", logs.append)
        self.assertTrue(logs[0].startswith("could not write"))

    def test_it_never_writes_through_a_link(self):
        with tempfile.TemporaryDirectory() as d:
            target, marker = pathlib.Path(d) / "target", pathlib.Path(d) / V.NEEDS_REBOOT
            target.write_text("keep")
            marker.symlink_to(target)
            V.needs_reboot(marker, "why", lambda m: None)
            self.assertEqual(target.read_text(), "keep")


class RealTime(unittest.TestCase):
    def setUp(self):
        self.set, self.saved = [], os.sched_setscheduler
        os.sched_setscheduler = lambda pid, policy, param: self.set.append((pid, policy, param.sched_priority))

    def tearDown(self):
        os.sched_setscheduler = self.saved

    def test_fifo_under_steamvrs_tracking_threads(self):
        logs = []
        V.real_time(logs.append, "")
        self.assertEqual([(p, prio) for p, _, prio in self.set], [(0, V.RT_PRIORITY)])
        self.assertTrue(self.set[0][1] & os.SCHED_FIFO == os.SCHED_FIFO)
        self.assertLess(V.RT_PRIORITY, 20)
        self.assertEqual(logs, ["real-time priority: FIFO %d" % V.RT_PRIORITY])

    def test_zero_or_too_high_leaves_it_ordinary(self):
        for raw in ("0", "20", "99", "-1"):
            V.real_time(lambda m: None, raw)
        self.assertEqual(self.set, [])

    def test_a_refusal_is_logged_not_raised(self):
        def refuse(*a):
            raise PermissionError(1, "Operation not permitted")
        os.sched_setscheduler, logs = refuse, []
        V.real_time(logs.append, "5")
        self.assertTrue(logs[0].startswith("real-time priority: not set"))


if __name__ == "__main__":
    unittest.main()
