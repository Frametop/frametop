"""A save is relative to where the screens were last arranged from, which ft-screens keeps
(ft_arrangedfrom, screens/arrangedfrom.h): not to the head as Save is pressed, and in a temporary
universe as in a room. Against a fake ft-screens socket; no SteamVR.

  python3 layout/tests/test_arrangedfrom.py
"""
import os
import pathlib
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.realpath(__file__))))
import ft_arrangedfrom  # noqa: E402
import ft_layout  # noqa: E402

PATHS = ("CONF_PATH", "LAYOUT_PATH", "ANCHOR_PATH")


def world(anchor, pos, face, roll=0.0):
    """A panel placed in the anchor's head frame, as ft-screens' `get` answers it."""
    eye, heading = anchor
    x, y, z = ft_layout.panel_axes((face[0] + heading, face[1]), roll)
    centre = tuple(e + v for e, v in zip(eye, ft_layout.turn_yaw(pos, heading)))
    return "ok " + " ".join(f"{v:.5f}" for v in [*centre, *x, *y, *z, 2.0, 1.125, 0.0]) + " none"


class FakeScreens:
    """ft-screens with one screen, a head pose, and where the screens were arranged from as it
    keeps it. `old`: one from before the command. `gone`: it doesn't answer."""

    def __init__(self, head, screen, arranged=None, old=False, gone=False):
        self.head, self.screen, self.arranged, self.old, self.gone, self.asked = head, screen, arranged, old, gone, []

    @staticmethod
    def pose(frame):
        return "ok %.4f %.4f %.4f %.2f" % (*frame[0], frame[1])

    def ask(self, text, timeout=10.0):
        self.asked.append(text)
        if self.gone:
            raise ft_layout.NoAnswer("ft-screens didn't answer")
        f = text.split()
        if f[0] == "arrangedfrom":
            if self.old:
                raise RuntimeError("error unknown command")
            if len(f) == 5:
                self.arranged = (tuple(map(float, f[1:4])), float(f[4]))
            if self.arranged is None:
                raise RuntimeError("error not arranged yet")
            return self.pose(self.arranged)
        if text == "universe":
            return "ok 424242 temporary"
        if text == "head":
            if self.head is None:
                raise RuntimeError("error no head pose (headset off?)")
            return self.pose(self.head)
        if text == "screens":
            return "ok 1 1:1920x1080:2.000"
        if text == "remotes":
            return "ok 0"
        if text == "get 1":
            return self.screen
        if f[0] == "get":
            raise RuntimeError(f"error no screen {f[1]}")
        if f[0] == "recentre":
            return "ok 1 " + self.pose(self.head)[3:]
        return "ok"

    def close(self):
        pass


class ArrangedFrom(unittest.TestCase):
    RESET = ((0.5, 1.2, -0.2), 25.0)     # where the screens were arranged from
    NOW = ((-0.4, 1.05, 0.6), -110.0)    # where the head is as Save is pressed: looking at the settings window
    PLACE = (-0.3, 0.2, -1.5)            # the screen, round the reset position

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        tmp = pathlib.Path(self.tmp.name)
        self.real = {name: getattr(ft_layout, name) for name in (*PATHS, "screens_socket")}
        ft_layout.CONF_PATH = str(tmp / "frametop.conf")  # none: the screens backend
        ft_layout.LAYOUT_PATH = str(tmp / "layout.json")
        ft_layout.ANCHOR_PATH = str(tmp / "state" / "anchor.json")
        layout = dict(ft_layout.DEFAULTS, screens=[{"size": [1920, 1080], "metres": 2.0}])
        ft_layout.save_layout(layout)

    def tearDown(self):
        for name, value in self.real.items():
            setattr(ft_layout, name, value)
        self.tmp.cleanup()

    def screens(self, **more):
        sock = FakeScreens(self.NOW, world(self.RESET, self.PLACE, (10.0, -5.0)), **more)
        ft_layout.screens_socket = lambda: sock
        return sock

    def saved(self):
        return ft_layout.load_layout()["screens"][0]

    def assertNear(self, got, want, tol=2e-3):
        self.assertTrue(all(abs(a - b) <= tol for a, b in zip(got, want)), (got, want))

    def test_a_save_is_relative_to_where_the_screens_were_arranged_from(self):
        sock = self.screens(arranged=self.RESET)
        ft_layout.capture_screens()
        self.assertNear(self.saved()["pos"], self.PLACE)
        self.assertNear(self.saved()["face"], (10.0, -5.0), 0.05)
        self.assertNotIn("head", sock.asked)   # (where you look as you press Save doesn't matter)
        self.assertEqual(ft_layout.stored_anchor(), self.RESET)

    def test_it_saves_in_a_temporary_universe(self):
        # (the fake's universe is the dummy one: SteamVR has no room. Nothing asks.)
        sock = self.screens(arranged=self.RESET)
        ft_layout.capture_screens()
        self.assertNotIn("universe", sock.asked)
        self.assertEqual(ft_layout.load_layout()["mode"], "custom")

    def test_it_saves_without_a_head_pose_once_arranged(self):
        sock = self.screens(arranged=self.RESET)
        sock.head = None
        ft_layout.capture_screens()
        self.assertNear(self.saved()["pos"], self.PLACE)

    def test_where_ft_screens_carried_it_to_is_what_counts(self):
        # SteamVR found the room: the screen and where it was arranged from both jumped (here: by a
        # turn and a move), so the file's copy is stale and the save still comes out the same.
        ft_layout.save_anchor(*self.RESET)
        jumped = ((2.0, 1.7, 1.0), 25.0 + 164.0 - 360.0)
        sock = self.screens(arranged=jumped)
        sock.screen = world(jumped, self.PLACE, (10.0, -5.0))
        ft_layout.capture_screens()
        self.assertNear(self.saved()["pos"], self.PLACE)
        self.assertEqual(ft_layout.stored_anchor(), jumped)   # the preview's copy follows

    def test_nothing_arranged_yet_counts_from_the_head_now(self):
        sock = self.screens()
        ft_layout.capture_screens()
        self.assertEqual(sock.arranged, self.NOW)   # told: the next save is relative to the same place
        self.assertEqual(ft_layout.stored_anchor(), self.NOW)
        got = ft_layout.relative_pose(*self.pose_of(sock.screen), *self.NOW)
        self.assertNear(self.saved()["pos"], got["pos"])
        sock.head = ((3.0, 1.0, 3.0), 90.0)
        ft_layout.capture_screens()
        self.assertNear(self.saved()["pos"], got["pos"])

    @staticmethod
    def pose_of(reply):
        g = ft_layout.parse_get(reply)
        return g["center"], g["x"], g["z"]

    def test_an_older_ft_screens_saves_from_the_head_now(self):
        sock = self.screens(old=True)
        ft_layout.capture_screens()
        got = ft_layout.relative_pose(*self.pose_of(sock.screen), *self.NOW)
        self.assertNear(self.saved()["pos"], got["pos"])
        self.assertEqual(ft_layout.stored_anchor(), self.NOW)

    def test_ft_screens_not_answering_saves_nothing(self):
        before = ft_layout.load_layout()
        self.screens(gone=True)
        with self.assertRaises(ft_layout.NoAnswer):
            ft_layout.capture_screens()
        self.assertEqual(ft_layout.load_layout(), before)
        self.assertIsNone(ft_layout.stored_anchor())

    def test_no_head_pose_and_nothing_arranged_saves_nothing(self):
        sock = self.screens()
        sock.head = None
        with self.assertRaisesRegex(RuntimeError, "no head pose"):
            ft_layout.capture_screens()
        self.assertIsNone(ft_layout.stored_anchor())

    def test_arranging_tells_ft_screens_where_from(self):
        sock = self.screens()
        ft_layout.apply_screens()
        self.assertEqual(sock.arranged, self.NOW)
        self.assertEqual(ft_layout.stored_anchor(), self.NOW)

    def test_a_reset_tells_ft_screens_where_it_put_you(self):
        sock = self.screens(arranged=self.RESET)
        self.assertEqual(ft_layout.recenter_screens(), 1)
        self.assertEqual(sock.arranged, self.NOW)
        self.assertEqual(ft_layout.stored_anchor(), self.NOW)

    def test_what_ft_screens_answers(self):
        sock = self.screens(arranged=self.RESET)
        self.assertEqual(ft_arrangedfrom.asked(sock), self.RESET)
        sock.arranged = None
        self.assertIsNone(ft_arrangedfrom.asked(sock))
        self.assertIsNone(ft_arrangedfrom.asked(self.screens(old=True)))
        ft_arrangedfrom.tell(self.screens(old=True), *self.NOW)   # (logged, not raised)
        with self.assertRaises(ft_layout.NoAnswer):
            ft_arrangedfrom.tell(self.screens(gone=True), *self.NOW)


if __name__ == "__main__":
    unittest.main()
