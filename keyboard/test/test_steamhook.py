"""steamhook.py, offline: its thread against a fake Steam session (what evaluate() answers is
scripted), and steamhook.js itself under node against a fake Steam window, when node is
installed (steamhook-test.js)."""
import os
import select
import shutil
import subprocess
import sys
import threading
import time
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "host"))
import steamhook  # noqa: E402
import steamui  # noqa: E402  (steamhook put steam/ on the path)


class FakeSession:
    """Answers the install with True and each poll with the next scripted state; a poll answer
    of "gone" is Steam going away."""

    def __init__(self, polls):
        self.polls = list(polls)
        self.seen = []
        self.closed = False
        self.lock = threading.Lock()

    def evaluate(self, expression, timeout=2.0):
        with self.lock:
            self.seen.append(expression)
        if expression.startswith("(") and "install(root, leaseMs)" in expression:
            return True
        if ".poll(" in expression:
            state = self.polls.pop(0) if self.polls else {"kept": 0}
            if state == "gone":
                raise steamui.SteamUnreachable("gone")
            return state
        return None

    def close(self):
        self.closed = True


class SteamHookTest(unittest.TestCase):
    def results(self, hook, want, seconds=3.0):
        out, end = [], time.monotonic() + seconds
        while time.monotonic() < end and len(out) < want:
            if select.select([hook], [], [], 0.05)[0]:
                out += hook.results()
        return out

    def test_installs_and_polls_with_whether_frametops_keyboard_is_in_service(self):
        session = FakeSession([{"kept": 0, "ask": False, "done": False}, {"kept": 2, "ask": True, "done": False},
                               {"kept": 0, "ask": False, "done": True},
                               {"kept": 1, "ask": False, "done": False, "button": True}])
        hook = steamhook.SteamHook(lambda: session, source="(function install(root, leaseMs) {})")
        hook.shut = True
        hook.start()
        try:
            got = self.results(hook, 6)
            # a poll with nothing kept, asked or done says nothing
            self.assertEqual(got, [("steam", True), ("kept", 2), ("ask",), ("done",), ("kept", 1), ("button",)])
            self.assertEqual(session.seen[0], "((function install(root, leaseMs) {}))(globalThis, 1500)")
            self.assertIn("poll(true)", session.seen[1])
            hook.shut = False
            end = time.monotonic() + 3
            while time.monotonic() < end and "poll(false)" not in session.seen[-1]:
                time.sleep(0.02)
            self.assertIn("poll(false)", session.seen[-1])
        finally:
            hook.stop()
        self.assertTrue(session.closed)
        self.assertEqual(session.seen[-1], f"{steamhook.GLOBAL}?.dispose()")   # out at once
        with self.assertRaises(OSError):
            os.fstat(hook.fileno())   # its wake pipe is closed

    def test_steam_going_away_is_said_and_tried_again(self):
        sessions = []

        def factory():
            sessions.append(FakeSession(["gone"] if len(sessions) == 0 else []))
            return sessions[-1]
        old = steamhook.RETRY
        steamhook.RETRY = 0.05
        hook = steamhook.SteamHook(factory, source="(function install(root, leaseMs) {})")
        hook.start()
        try:
            got = self.results(hook, 3)
            self.assertEqual(got[:3], [("steam", True), ("steam", False), ("steam", True)])
        finally:
            hook.stop()
            steamhook.RETRY = old


@unittest.skipUnless(shutil.which("node"), "steamhook.js's test needs node, which isn't installed here")
class SteamHookJs(unittest.TestCase):
    def test_in_a_fake_steam_window(self):
        done = subprocess.run(["node", str(HERE / "steamhook-test.js"), str(HERE.parent / "host" / "steamhook.js")],
                              capture_output=True, text=True, timeout=60, env=dict(os.environ, NODE_OPTIONS=""))
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)


if __name__ == "__main__":
    unittest.main()
