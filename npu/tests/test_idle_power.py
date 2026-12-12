"""npu/app/npud/v30a_serve.py's Service, offline: HMX power is held only while a client is connected. The
self-test's hold is released before the first client, each client's session holds it before its HELLO (the
server's admit hook), and the session's end releases it, whether the client left, a reply dropped it, or it was
gone before its HELLO. A hold that finds the gate busy turns the client away; a release that couldn't claim the
gate keeps the hold for the next try; one that poisoned the session raises and leaves nothing for the teardown to
release again. A request that fails without harming the session is answered BAD and the daemon serves on. A
request and a hold wait for the gate only within the client's own wait (dspgate's budgets), and after
dspgate.GIVE_UP_S of nothing but refusals the daemon gives up."""
import pathlib
import sys
import types
import unittest

import numpy as np

NPUD = pathlib.Path(__file__).resolve().parents[1] / "app/npud"
sys.path.insert(0, str(NPUD))
import completion        # noqa: E402
import dspgate           # noqa: E402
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
        self.claim_timeout, self.budgets = 0.5, []

    def _hold_power(self):
        self.budgets.append(("hold", self.claim_timeout))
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


class Clock:
    """a monotonic clock that moves STEP seconds each read"""

    def __init__(self, step):
        self.t, self.step = 0.0, step

    def __call__(self):
        self.t += self.step
        return self.t


def serve(events, replies=(), fail_release=None, fail_hold=None, crops=None, refusable=(ValueError,), clock=None):
    calls, logs = [], []
    runner = types.SimpleNamespace(dev=Dev(calls, fail_release, fail_hold), held_power=None)
    runner.held_power = runner.dev._hold_power()        # main's, for the self-test
    memory = types.SimpleNamespace(map=bytearray(T.SHM_BYTES))
    served = types.SimpleNamespace(gid=0)
    svc = V.Service(Server(events, calls, replies), memory, served, logs.append, refusable)
    if crops is not None:
        svc.crops = crops
    if clock is not None:
        svc.refusals = dspgate.Refusals(clock)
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
            raise completion.Refused("Mercury replay metadata or budget differs: a job over its budget")
        calls, runner, svc = serve([("joined", None), ("request", b"\x01"), ("request", b"\x01")],
                                   replies=[True, True], crops=crops)
        self.assertEqual(svc.stats["errors"], 2)
        self.assertEqual(calls[-2:], [("request",), ("request",)])
        self.assertEqual(runner.held_power, 2)      # still the client's: nothing ended its session
        self.assertTrue(any(m.startswith("request refused: Mercury replay") for m in svc.logs))

    def test_a_failure_in_a_poisoned_session_is_not_refused(self):
        def crops(runner, crops, done=None):
            runner.dev._transport.poisoned = True
            raise completion.Refused("refused, but the session is gone")
        with self.assertRaises(completion.Refused):
            serve([("joined", None), ("request", b"\x01")], replies=[True], crops=crops)

    def test_a_busy_gate_in_a_request_is_answered_bad(self):
        def crops(runner, crops, done=None):
            raise Busy("CDSP operation gate is busy")
        calls, runner, svc = serve([("joined", None), ("request", b"\x01")], replies=[True], crops=crops,
                                   refusable=(ValueError, Busy))
        self.assertEqual(svc.stats["errors"], 1)
        self.assertEqual(runner.held_power, 2)
        self.assertIn("request refused: CDSP operation gate is busy", svc.logs)

    def test_a_request_waits_for_the_gate_only_within_the_clients_wait(self):
        seen = []

        def crops(runner, crops, done=None):
            seen.append(runner.dev.claim_timeout)
            raise Busy("CDSP operation gate is busy")
        calls, runner, svc = serve([("joined", None), ("request", b"\x01")], replies=[True], crops=crops,
                                   refusable=(ValueError, Busy))
        self.assertEqual(seen, [dspgate.REQUEST_CLAIM_S])
        self.assertEqual(runner.dev.budgets, [("hold", 0.5), ("hold", dspgate.ADMIT_CLAIM_S)])
        self.assertEqual(runner.dev.claim_timeout, 0.5)     # put back after each
        self.assertLess(dspgate.REQUEST_CLAIM_S, 0.050)     # ft-hands' NpuSession::kTimeoutMs
        self.assertLess(dspgate.ADMIT_CLAIM_S, 0.200)       # ft-hands' NpuClient::kHelloMs

    def test_refused_requests_past_the_give_up_time_end_the_daemon(self):
        def crops(runner, crops, done=None):
            raise Busy("CDSP operation gate is busy")
        events = [("joined", None)] + [("request", b"\x01")] * 5
        with self.assertRaises(Busy):
            serve(events, replies=[True] * 5, crops=crops, refusable=(ValueError, Busy),
                  clock=Clock(dspgate.GIVE_UP_S / 3))

    def test_clients_turned_away_past_the_give_up_time_end_the_daemon(self):
        with self.assertRaises(Busy):
            serve([("joined", None)] * 5, fail_hold="busy", clock=Clock(dspgate.GIVE_UP_S / 3))

    def test_a_served_frame_starts_the_give_up_time_again(self):
        n = []

        def crops(runner, crops, done=None):
            n.append(1)
            if len(n) % 3 == 0:
                return done(np.zeros(4, np.float32), 0)
            raise Busy("CDSP operation gate is busy")
        events = [("joined", None)] + [("request", b"\x01")] * 9
        calls, runner, svc = serve(events, replies=[True] * 9, crops=crops, refusable=(ValueError, Busy),
                                   clock=Clock(dspgate.GIVE_UP_S / 3))
        self.assertEqual(svc.stats["frames"], 3)
        self.assertEqual(svc.stats["errors"], 6)

    def test_a_signal_during_a_refused_hold_stops(self):
        calls = []
        runner = types.SimpleNamespace(dev=Dev(calls, fail_hold="busy"), held_power=None)
        runner.dev.n = 1                            # past main's hold
        svc = V.Service(Server([], calls), types.SimpleNamespace(map=bytearray(T.SHM_BYTES)),
                        types.SimpleNamespace(gid=0), lambda m: None)
        svc.stopping = True                         # SIGTERM while the hold waited for the gate
        with self.assertRaises(V.Stop):
            svc.admit(runner)

    def test_frames_are_counted_from_each_clients_own_hold(self):
        def crops(runner, crops, done=None):
            done(np.zeros(4, np.float32), 0.0)
        _, _, svc = serve([("joined", None), ("request", b"\x01"), ("left", None), ("gone before hello", None)],
                          replies=[True], crops=crops)
        left = [m for m in svc.logs if m.startswith("client left")]
        self.assertEqual(left, ["client left after 1 frames, HMX power off", "client left after 0 frames, HMX power off"])

    def test_logs_say_when_power_is_on_and_off(self):
        _, _, svc = serve([("joined", None), ("left", None)])
        self.assertEqual(svc.logs[0], "HMX power off until a client connects")
        self.assertRegex(svc.logs[1], r"^client connected, HMX power held \(\d+\.\d ms\)$")
        self.assertEqual(svc.logs[2], "client left after 0 frames, HMX power off")


if __name__ == "__main__":
    unittest.main()
