"""npu/app/npud/v30a_serve.py's Service, offline: HMX power is held only while a client is connected. The
self-test's hold is released before the first client, each client's session holds it, and the session's end
releases it, whether the client left or a reply dropped it. A failed release leaves nothing for the teardown to
release again."""
import pathlib
import sys
import types
import unittest

NPUD = pathlib.Path(__file__).resolve().parents[1] / "app/npud"
sys.path.insert(0, str(NPUD))
import transport as T    # noqa: E402
import v30a_serve as V   # noqa: E402


class Dev:
    """device._hold_power and _release_power as the runner's hooks see them: a log of the calls"""

    def __init__(self, calls, fail_release=False):
        self.calls, self.fail_release, self.n = calls, fail_release, 0

    def _hold_power(self):
        self.n += 1
        self.calls.append(("hold", self.n))
        return self.n

    def _release_power(self, held):
        self.calls.append(("release", held))
        if self.fail_release:
            raise RuntimeError("release failed")


class Server:
    """the doorbell: wait() gives the events in order, then the daemon stops (as a signal while idle would)"""

    def __init__(self, events, calls, replies=()):
        self.events, self.calls, self.replies = list(events), calls, list(replies)

    def listen(self):
        self.calls.append(("listen",))

    def wait(self):
        if not self.events:
            raise V.Stop()
        ev = self.events.pop(0)
        self.calls.append(ev[:1])
        return ev

    def reply(self, b):
        return self.replies.pop(0)


def serve(events, replies=(), fail_release=False):
    calls = []
    runner = types.SimpleNamespace(dev=Dev(calls, fail_release), held_power=None)
    runner.held_power = runner.dev._hold_power()        # main's, for the self-test
    memory = types.SimpleNamespace(map=bytearray(T.SHM_BYTES))
    served = types.SimpleNamespace(gid=0)
    svc = V.Service(Server(events, calls, replies), memory, served, lambda m: None)
    try:
        svc.serve(runner)
    except V.Stop:
        pass
    return calls, runner, svc


class IdlePower(unittest.TestCase):
    def test_off_before_the_first_client(self):
        calls, runner, _ = serve([])
        self.assertEqual(calls, [("hold", 1), ("release", 1), ("listen",)])
        self.assertIsNone(runner.held_power)

    def test_held_while_connected_off_between(self):
        calls, runner, _ = serve([("joined", None), ("left", None), ("joined", None), ("left", None)])
        self.assertEqual(calls, [("hold", 1), ("release", 1), ("listen",),
                                 ("joined",), ("hold", 2), ("left",), ("release", 2),
                                 ("joined",), ("hold", 3), ("left",), ("release", 3)])
        self.assertIsNone(runner.held_power)

    def test_still_held_while_a_client_is_connected(self):
        calls, runner, _ = serve([("joined", None)])
        self.assertEqual(calls[-2:], [("joined",), ("hold", 2)])
        self.assertEqual(runner.held_power, 2)      # main's teardown releases it

    def test_a_dropped_client_releases(self):
        # a malformed request whose BAD reply finds the client gone: wait() reports no 'left' for it
        calls, runner, svc = serve([("joined", None), ("request", b"\xff")], replies=[False])
        self.assertEqual(calls[-4:], [("joined",), ("hold", 2), ("request",), ("release", 2)])
        self.assertIsNone(runner.held_power)
        self.assertEqual(svc.stats["errors"], 1)

    def test_a_failed_release_is_not_released_again(self):
        calls = []
        runner = types.SimpleNamespace(dev=Dev(calls, fail_release=True), held_power=7)
        with self.assertRaises(RuntimeError):
            V.Service.release_power(runner)
        self.assertIsNone(runner.held_power)

    def test_hold_is_idempotent(self):
        calls = []
        runner = types.SimpleNamespace(dev=Dev(calls), held_power=None)
        V.Service.hold_power(runner)
        V.Service.hold_power(runner)
        self.assertEqual(calls, [("hold", 1)])


if __name__ == "__main__":
    unittest.main()
