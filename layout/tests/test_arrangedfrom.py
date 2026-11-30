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

PATHS = ("CONF_PATH", "LAYOUT_PATH", "ANCHOR_PATH", "STREAMS_ONLY_PATH")


def world(anchor, pos, face, roll=0.0):
    """A panel placed in the anchor's head frame, as ft-screens' `get` answers it."""
    eye, heading = anchor
    x, y, z = ft_layout.panel_axes((face[0] + heading, face[1]), roll)
    centre = tuple(e + v for e, v in zip(eye, ft_layout.turn_yaw(pos, heading)))
    return "ok " + " ".join(f"{v:.5f}" for v in [*centre, *x, *y, *z, 2.0, 1.125, 0.0]) + " none"


class FakeScreens:
    """ft-screens with one screen, a head pose, and where the screens were arranged from as it
    keeps it: told, or set by its own reset when that moves a panel. `old`: one from before the
    command. `gone`: it doesn't answer. `moved`: how many panels its reset moves."""

    def __init__(self, head, screen, arranged=None, old=False, gone=False, moved=1, refuses=()):
        self.head, self.screen, self.arranged, self.old, self.gone, self.asked = head, screen, arranged, old, gone, []
        self.moved, self.refuses = moved, tuple(refuses)   # refuses: the commands it won't take, by how they start

    @staticmethod
    def pose(frame):
        return "ok %.4f %.4f %.4f %.2f" % (*frame[0], frame[1])

    def ask(self, text, timeout=10.0):
        self.asked.append(text)
        if self.gone:
            raise ft_layout.NoAnswer("ft-screens didn't answer")
        if self.refuses and text.startswith(self.refuses):
            raise RuntimeError(f"error no screen {text.split()[1]}")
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
            if self.moved and not self.old:
                self.arranged = self.head
            return f"ok {self.moved} " + self.pose(self.head)[3:]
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
        ft_layout.STREAMS_ONLY_PATH = str(tmp / "frametop-streams-only")  # none: the desktop's screens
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

    def test_nothing_arranged_yet_is_told_as_the_head_is_read(self):
        # ... before the save asks anything else: a universe change in between would leave it in
        # the old one's coordinates, and of the new one. A save that then fails leaves it told.
        sock = self.screens()
        real = sock.ask

        def ask(text, timeout=10.0):
            if text == "get 1":
                sock.asked.append(text)
                raise RuntimeError("error no screen 1")
            return real(text, timeout)
        sock.ask = ask
        before = ft_layout.load_layout()
        with self.assertRaisesRegex(RuntimeError, "no screen 1"):
            ft_layout.capture_screens()
        self.assertEqual(sock.asked[:3], ["arrangedfrom", "head", "arrangedfrom %.4f %.4f %.4f %.2f" % (*self.NOW[0], self.NOW[1])])
        self.assertEqual(ft_layout.load_layout(), before)
        self.assertIsNone(ft_layout.stored_anchor())
        sock.ask, sock.head = real, ((3.0, 1.0, 3.0), 90.0)
        ft_layout.capture_screens()   # the next one, from elsewhere: relative to the same place
        got = ft_layout.relative_pose(*self.pose_of(sock.screen), *self.NOW)
        self.assertNear(self.saved()["pos"], got["pos"])

    def test_arranging_tells_ft_screens_where_from_with_the_first_screen_placed(self):
        # (next to that screen's own command, so both are of one universe: not back when the head
        # was read, before the screens took their sizes, and not after the last screen either)
        ft_layout.save_layout(dict(ft_layout.load_layout(), screens=[{"size": [1920, 1080], "metres": 2.0}] * 2))
        sock = self.screens()
        ft_layout.apply_screens()
        self.assertEqual(sock.arranged, self.NOW)
        self.assertEqual(ft_layout.stored_anchor(), self.NOW)
        told = [i for i, a in enumerate(sock.asked) if a.startswith("arrangedfrom ")]
        self.assertEqual(len(told), 1)
        self.assertTrue(sock.asked[told[0] - 1].startswith("place 1 "), sock.asked)
        self.assertTrue([a for a in sock.asked[told[0]:] if a.startswith("place 2 ")], sock.asked)

    def test_an_apply_that_places_no_screen_leaves_where_they_were_arranged_from(self):
        sock = self.screens(arranged=self.RESET, refuses=("place 1 ",))
        ft_layout.save_anchor(*self.RESET)
        with self.assertRaisesRegex(RuntimeError, "no screen 1"):
            ft_layout.apply_screens()
        self.assertIn("width 1 2.0000", sock.asked)   # (it got as far as placing)
        self.assertEqual(sock.arranged, self.RESET)
        self.assertEqual(ft_layout.stored_anchor(), self.RESET)

    def streams_only(self, **display):
        """No desktop, so none of its screens is placed: one remote display, with `display`'s keys."""
        pathlib.Path(ft_layout.STREAMS_ONLY_PATH).touch()
        host = {"name": "linuxpc", "address": "192.0.2.30",
                "displays": [dict({"id": "linuxpc-dp-2", "client": "frametop-1", "app": "Desktop"}, **display)]}
        ft_layout.save_layout(dict(ft_layout.load_layout(), hosts=[host]))

    def test_streams_only_tells_it_with_the_remote_displays_placed(self):
        self.streams_only()
        sock = self.screens(arranged=self.RESET)
        ft_layout.apply_screens()
        places = [i for i, a in enumerate(sock.asked) if a.startswith("place ")]
        self.assertEqual([sock.asked[i].split()[1] for i in places], ["101"])
        told = [i for i, a in enumerate(sock.asked) if a.startswith("arrangedfrom ")]
        self.assertEqual(len(told), 1)
        self.assertGreater(told[0], places[0])
        self.assertEqual(sock.arranged, self.NOW)
        self.assertEqual(ft_layout.stored_anchor(), self.NOW)

    def test_streams_only_with_no_remote_display_placed_leaves_it(self):
        # (none set up, each one disconnected, or ft-screens refusing each: nothing is round the
        # head now, and one that reconnects comes back where it was)
        for display, refuses in (None, ()), ({"off": True}, ()), ({}, ("place 101 ",)):
            with self.subTest(display=display, refuses=refuses):
                if display is None:
                    pathlib.Path(ft_layout.STREAMS_ONLY_PATH).touch()
                else:
                    self.streams_only(**display)
                sock = self.screens(arranged=self.RESET, refuses=refuses)
                ft_layout.apply_screens()
                self.assertFalse([a for a in sock.asked if a.startswith("arrangedfrom")])
                self.assertEqual(sock.arranged, self.RESET)

    def test_a_reset_is_one_command_and_ft_screens_keeps_where_itself(self):
        sock = self.screens(arranged=self.RESET)
        self.assertEqual(ft_layout.recenter_screens(), 1)
        self.assertFalse([a for a in sock.asked if a.startswith("arrangedfrom")])   # nothing told after the move
        self.assertEqual(sock.arranged, self.NOW)
        self.assertEqual(ft_layout.stored_anchor(), self.NOW)

    def test_a_reset_that_moves_nothing_changes_nothing(self):
        ft_layout.save_anchor(*self.RESET)
        sock = self.screens(arranged=self.RESET, moved=0)
        self.assertEqual(ft_layout.recenter_screens(), 0)
        self.assertEqual(sock.arranged, self.RESET)
        self.assertEqual(ft_layout.stored_anchor(), self.RESET)

    def test_what_ft_screens_answers(self):
        sock = self.screens(arranged=self.RESET)
        self.assertEqual(ft_arrangedfrom.asked(sock), self.RESET)
        said = []
        self.assertEqual(ft_arrangedfrom.saved_from(sock, said.append), self.RESET)
        sock.arranged = None
        self.assertIsNone(ft_arrangedfrom.asked(sock))
        self.assertIsNone(sock.arranged)   # (asking tells nothing)
        self.assertEqual(ft_arrangedfrom.saved_from(sock, said.append), self.NOW)
        self.assertEqual(sock.arranged, self.NOW)
        self.assertIsNone(ft_arrangedfrom.asked(self.screens(old=True)))
        self.assertEqual(said, [])
        ft_arrangedfrom.tell(self.screens(old=True), *self.NOW, said.append)   # (logged, not raised)
        self.assertEqual(len(said), 1)

    def test_no_answer_is_raised_on_whichever_copy_of_ft_layout_made_the_socket(self):
        # The tests load ft_layout under other names too, each with its own NoAnswer class: what
        # counts is that it is ask's own kind of RuntimeError, not which module's.
        class NoAnswer(RuntimeError):
            pass

        class Gone:
            def ask(self, text, timeout=10.0):
                raise NoAnswer("ft-screens didn't answer")
        said = []
        for call in (lambda: ft_arrangedfrom.tell(Gone(), *self.NOW, said.append), lambda: ft_arrangedfrom.asked(Gone()),
                     lambda: ft_arrangedfrom.saved_from(Gone(), said.append)):
            with self.assertRaises(NoAnswer):
                call()
        with self.assertRaises(ft_layout.NoAnswer):
            ft_arrangedfrom.tell(self.screens(gone=True), *self.NOW, said.append)
        self.assertEqual(said, [])

    def test_it_doesnt_import_ft_layout(self):
        # (ft_layout imports it: the other way round as well, a test's copy of ft_layout under
        # another name got a second ft_layout, whose NoAnswer isn't the socket's)
        import ast
        tree = ast.parse(pathlib.Path(ft_arrangedfrom.__file__).read_text())
        names = [a.name for n in ast.walk(tree) if isinstance(n, ast.Import) for a in n.names]
        names += [n.module for n in ast.walk(tree) if isinstance(n, ast.ImportFrom)]
        self.assertNotIn("ft_layout", names)


if __name__ == "__main__":
    unittest.main()
