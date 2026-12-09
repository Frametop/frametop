#!/usr/bin/env python3
"""conf/ft_game_poses.py: each VR game's own hand pose. The file's lines (as the driver's
pointer/driver/hands/gamepose.h reads them too), the game keys' defaults and actions, which way each
nudge moves each hand, and input/game_pose_keys.py's nudge from a game key to the saved file.
Files only in a temporary folder."""
import os
import sys
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "conf"))
sys.path.insert(0, os.path.join(ROOT, "input"))
import ft_game_poses as gp  # noqa: E402
import ft_store  # noqa: E402
import game_pose_keys  # noqa: E402
from ft_input_actions import combo_name  # noqa: E402


class File(unittest.TestCase):
    def test_round_trip(self):
        games = {"steam.app.620980": {"name": "Beat Saber", "left": [1, 2, 3, 4, 5, 6], "right": [-1, 0.5, 0, 0, 0, 7]},
                 "system.generated.x": {"name": "", "left": [0] * 6, "right": [0] * 6}}
        self.assertEqual(gp.parse(gp.format_games(games)), games)

    def test_line_format(self):
        text = gp.format_games({"steam.app.1": {"name": "A  Game\twith tabs", "left": [2, 0, 0, 0, 0, 0],
                                                "right": [0, 0, 0, 0, 0, -5]}})
        self.assertIn("steam.app.1 L 2 0 0 0 0 0 R 0 0 0 0 0 -5 A Game with tabs\n", text)
        self.assertTrue(text.startswith("#"))

    def test_bad_lines_are_skipped_and_later_lines_win(self):
        text = ("# a comment\n\nshort L 1 2 R\nbad L 1 2 3 4 5 x R 0 0 0 0 0 0\nnoL X 1 2 3 4 5 6 R 0 0 0 0 0 0\n"
                "nan L nan 0 0 0 0 0 R 0 0 0 0 0 0\n"
                "g L 1 0 0 0 0 0 R 0 0 0 0 0 0 First\ng L 9 0 0 0 0 0 R 0 0 0 0 0 0 Second\n")
        self.assertEqual(gp.parse(text), {"g": {"name": "Second", "left": [9, 0, 0, 0, 0, 0], "right": [0] * 6}})

    def test_values_held_within_range(self):
        games = gp.parse("g L 500 -500 0 900 -900 0 R 0 0 0 0 0 0\n")
        self.assertEqual(games["g"]["left"], [180, -180, 0, 200, -200, 0])

    def test_update_and_load(self):
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "sub", "poses.conf")
            self.assertEqual(gp.load(path), {})
            games = {"k": {"name": "N", "left": [0] * 6, "right": [1] * 6}}
            gp.update(lambda g: g.update(games), path)
            self.assertEqual(gp.load(path), games)
            self.assertEqual(sorted(os.listdir(os.path.dirname(path))), [".poses.conf.lock", "poses.conf"])
            before = os.stat(path).st_ino
            gp.update(lambda g: False, path)   # nothing to change: not written
            self.assertEqual(os.stat(path).st_ino, before)

    def test_update_holds_the_lock(self):
        """Two writers take turns (the relay's game keys and Settings): a second one while the first
        holds the lock waits for it, here (the same program) at once a StoreError."""
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "poses.conf")
            with self.assertRaises(ft_store.StoreError):
                gp.update(lambda g: gp.update(lambda h: None, path), path)

    def test_update_never_writes_over_a_file_that_doesnt_read(self):
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "poses.conf")
            with open(path, "w") as f:
                f.write("k L 1 0 0 0 0 0 R 0 0 0 0 0 0 Kept\n")
            os.chmod(path, 0)
            try:
                if os.access(path, os.R_OK):
                    self.skipTest("running as root: every file reads")
                self.assertEqual(gp.load(path), {})   # to show: nothing
                with self.assertRaises(OSError):
                    gp.update(lambda g: g.clear(), path)
            finally:
                os.chmod(path, 0o644)
            with open(path) as f:
                self.assertIn("Kept", f.read())

    def test_bytes_not_utf8_still_read(self):
        with tempfile.TemporaryDirectory() as d:
            path, app = os.path.join(d, "poses.conf"), os.path.join(d, "game-app")
            with open(path, "wb") as f:
                f.write(b"k L 1 0 0 0 0 0 R 0 0 0 0 0 0 Caf\xe9\n")
            self.assertEqual(gp.load(path)["k"]["name"], "Caf\ufffd")
            with open(app, "wb") as f:
                f.write(b"steam.app.1\tCaf\xe9\n")
            open(os.path.join(d, gp.IN_GAME), "w").close()
            self.assertEqual(gp.current_game(app), ("steam.app.1", "Caf\ufffd"))


class Agree(unittest.TestCase):
    """The numbers and keys pointer/tests/handskeleton-test.cpp checks gamepose.h with: both sides
    read every line alike."""

    def reads(self, number):
        return "k" in gp.parse(f"k L {number} 0 0 0 0 0 R 0 0 0 0 0 0\n")

    def test_numbers(self):
        for ok in ("12", "-4", "+3", "2.5", ".5", "-.5", "2."):
            self.assertTrue(self.reads(ok), ok)
        for bad in ("0x10", "1_0", "1e3", "inf", "nan", ".", "-", "1,5", "--1", "\u0661\u0662"):
            self.assertFalse(self.reads(bad), bad)

    def test_long_numbers(self):
        self.assertFalse(self.reads("9" * 400))
        self.assertTrue(self.reads("9" * 15))
        self.assertFalse(self.reads("1" * 16))   # (past 15 whole digits: refused, never rounded apart)
        self.assertTrue(self.reads("1." + "5" * 330))

    def test_carriage_returns(self):
        # Read from a file as the driver reads it: a lone CR doesn't start a line, and inside one it's a space.
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "poses.conf")
            with open(path, "w", newline="") as f:
                f.write("x\rk L 1 0 0 0 0 0 R 0 0 0 0 0 0\n")
            self.assertNotIn("k", gp.load(path))
            with open(path, "w", newline="") as f:
                f.write("k L 1 0 0 0 0 0\rR 0 0 0 0 0 0\n")
            self.assertIn("k", gp.load(path))

    def test_keys(self):
        for bad in ("#steam.app.1", "a\vb", "caf\u00e9", "a\u00a0b", "a\x01b", "a\x1cb", "a\u2028b"):
            self.assertFalse(gp.app_key_ok(bad), repr(bad))
            self.assertEqual(gp.parse(f"{bad} L 0 0 0 0 0 0 R 0 0 0 0 0 0\n"), {})
        self.assertTrue(gp.app_key_ok("steam.app.620980"))

    def test_written_numbers_read_back(self):
        for v in (0.00001, -0.0, 2.5, -12, 199.999999):
            text = gp._num(v)
            self.assertTrue(gp._DECIMAL.fullmatch(text), text)
            self.assertAlmostEqual(float(text), v, places=6)

    def test_global_trim(self):
        conf = {"HANDS_GAME_TILT": "4", "HANDS_GAME_TURN": "x", "HANDS_GAME_UP": "999"}
        self.assertEqual(gp.global_trim(conf), [4, 0, 0, 0, 0, 200])
        self.assertEqual(gp.global_trim({"HANDS_GAME_ROLL": " "}), [0, 0, 0, 0, 0, 0])

    def test_current_game(self):
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "game-app")
            open(os.path.join(d, gp.IN_GAME), "w").close()
            self.assertIsNone(gp.current_game(path))
            with open(path, "w") as f:
                f.write("steam.app.5\tSome Game\n")
            self.assertEqual(gp.current_game(path), ("steam.app.5", "Some Game"))
            os.remove(os.path.join(d, gp.IN_GAME))   # left behind: no game runs
            self.assertIsNone(gp.current_game(path))
            open(os.path.join(d, gp.IN_GAME), "w").close()
            with open(path, "w") as f:
                f.write("has space\tx\n")
            self.assertIsNone(gp.current_game(path))


class Keys(unittest.TestCase):
    def test_defaults(self):
        names = {combo_name(c): gp.action_label(a) for c, a in gp.DEFAULT_BINDINGS.items()}
        self.assertEqual(names["Alt+Meta+W"], "Left hand: aim down")
        self.assertEqual(names["Shift+Meta+S"], "Right hand: aim up")
        self.assertEqual(names["Alt+Meta+R"], "Left hand: move left")
        self.assertEqual(names["Shift+Meta+F"], "Right hand: move right")
        self.assertEqual(names["Shift+Meta+,"], "Right hand: move back")
        self.assertEqual(names["Alt+Meta+."], "Left hand: move forward")
        self.assertEqual(len(gp.DEFAULT_BINDINGS), 24)
        self.assertEqual(sorted(gp.DEFAULT_BINDINGS.values()), sorted(gp.ACTIONS))
        self.assertEqual(gp.DEFAULT_COMBOS["hand_pose:right:move_forward"], "42+125+52")

    def test_bindings_from_rules(self):
        self.assertEqual(gp.bindings({}), gp.DEFAULT_BINDINGS)
        self.assertEqual(gp.bindings({gp.RULES_KEY: {}}), {})
        own = {"56+125+20": "hand_pose:left:aim_up", "1": "steam_menu", "2": "hand_pose:middle:aim_up"}
        self.assertEqual(gp.bindings({gp.RULES_KEY: own}), {"56+125+20": "hand_pose:left:aim_up"})

    def test_parse_action(self):
        self.assertEqual(gp.parse_action("hand_pose:right:roll_left"), ("right", "roll_left"))
        for bad in ("hand_pose:right", "hand_pose:up:aim_up", "steam_menu", None, 3):
            self.assertIsNone(gp.parse_action(bad))


class Nudges(unittest.TestCase):
    """Each key moves both hands the same way as the wearer sees it: the hand's own mirrored axes
    (turn and sideways inward, roll the top outward) take opposite signs on the two hands."""

    def moved(self, side, which):
        entry = {"left": [0] * 6, "right": [0] * 6}
        gp.nudge(entry, side, which)
        return entry[side]

    def test_wearer_directions(self):
        expect = {
            "aim_down": ([-2, 0, 0, 0, 0, 0], [-2, 0, 0, 0, 0, 0]),
            "aim_up": ([2, 0, 0, 0, 0, 0], [2, 0, 0, 0, 0, 0]),
            "aim_left": ([0, -2, 0, 0, 0, 0], [0, 2, 0, 0, 0, 0]),     # left hand: outward; right: inward
            "aim_right": ([0, 2, 0, 0, 0, 0], [0, -2, 0, 0, 0, 0]),
            "roll_left": ([0, 0, 2, 0, 0, 0], [0, 0, -2, 0, 0, 0]),    # the top toward the wearer's left
            "roll_right": ([0, 0, -2, 0, 0, 0], [0, 0, 2, 0, 0, 0]),
            "move_down": ([0, 0, 0, 0, 0, -5], [0, 0, 0, 0, 0, -5]),
            "move_up": ([0, 0, 0, 0, 0, 5], [0, 0, 0, 0, 0, 5]),
            "move_back": ([0, 0, 0, -5, 0, 0], [0, 0, 0, -5, 0, 0]),
            "move_forward": ([0, 0, 0, 5, 0, 0], [0, 0, 0, 5, 0, 0]),
            "move_left": ([0, 0, 0, 0, -5, 0], [0, 0, 0, 0, 5, 0]),
            "move_right": ([0, 0, 0, 0, 5, 0], [0, 0, 0, 0, -5, 0]),
        }
        self.assertEqual(set(expect), set(gp.NUDGES))
        for which, (left, right) in expect.items():
            self.assertEqual(self.moved("left", which), left, which)
            self.assertEqual(self.moved("right", which), right, which)

    def test_held_at_the_ends(self):
        entry = {"left": [179, 0, 0, 0, 0, 199], "right": [0] * 6}
        gp.nudge(entry, "left", "aim_up")
        gp.nudge(entry, "left", "move_up")
        self.assertEqual(entry["left"], [180, 0, 0, 0, 0, 200])

    def test_ensure_seeds_from_the_global_trim(self):
        games = {}
        entry = gp.ensure(games, "k", "Name", [3, 0, 0, 0, 0, 0])
        self.assertEqual(entry, {"name": "Name", "left": [3, 0, 0, 0, 0, 0], "right": [3, 0, 0, 0, 0, 0]})
        entry["left"][0] = 7
        self.assertEqual(games["k"]["right"][0], 3)   # the hands are copies
        self.assertIs(gp.ensure(games, "k", "", [0] * 6), entry)


class GameKeys(unittest.TestCase):
    def test_nudge_saves_the_running_games_line(self):
        with tempfile.TemporaryDirectory() as d:
            poses, app = os.path.join(d, "poses.conf"), os.path.join(d, "game-app")
            logs = []
            keys = game_pose_keys.GameKeys(lambda: {"HANDS_GAME_FORWARD": "10"}, logs.append, poses, app)
            self.assertIn("no VR game", keys.nudge("hand_pose:left:move_forward"))
            self.assertFalse(os.path.exists(poses))
            with open(app, "w") as f:
                f.write("steam.app.9\tNine\n")
            open(os.path.join(d, gp.IN_GAME), "w").close()
            said = keys.nudge("hand_pose:left:move_forward")
            self.assertIn("Left hand: move forward in Nine", said)
            self.assertEqual(gp.load(poses)["steam.app.9"], {"name": "Nine", "left": [0, 0, 0, 15, 0, 0],
                                                             "right": [0, 0, 0, 10, 0, 0]})

    def test_for_combo_only_in_a_named_game(self):
        with tempfile.TemporaryDirectory() as d:
            app = os.path.join(d, "game-app")
            keys = game_pose_keys.GameKeys(dict, print, os.path.join(d, "poses.conf"), app)
            open(os.path.join(d, gp.IN_GAME), "w").close()
            # a PC game over Steam Link: in a game, but none named: Meta+Shift+D stays desktopless'
            self.assertIsNone(keys.for_combo("42+125+32", True))
            with open(app, "w") as f:
                f.write("steam.app.9\tNine\n")
            self.assertIsNone(keys.for_combo("56+125+17", False))
            self.assertEqual(keys.for_combo("56+125+17", True), "hand_pose:left:aim_down")
            keys.set_rules({gp.RULES_KEY: {"56+125+20": "hand_pose:left:aim_up"}})
            self.assertIsNone(keys.for_combo("56+125+17", True))
            self.assertEqual(keys.for_combo("56+125+20", True), "hand_pose:left:aim_up")


if __name__ == "__main__":
    unittest.main()
