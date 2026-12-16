"""Frametop Settings' Hand pose per game (game_poses.py, GamePoses.qml on the Hands page), offline: the
running game and its first pose from the global sliders, setting and removing a game's pose, the game
keys' rows, rebinding one (its old combination goes, a lone key is refused), clearing one, putting one
key's default back and all the defaults, and the page loading with a row per game key. HOME is a
temporary directory; nothing goes to a relay. Needs PySide6 (the page's test: Kirigami too; the image's python3).
Run: python3 input-settings/test/test_game_poses.py"""
import os
import sys
import tempfile
import unittest
from pathlib import Path

HOME = tempfile.mkdtemp()
os.environ["HOME"] = HOME
os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "input-settings"))
sys.path.insert(0, str(ROOT / "settings"))
sys.path.insert(0, str(ROOT / "conf"))
import ft_game_poses as gp  # noqa: E402
import ft_input_settings as fis  # noqa: E402
import ft_settings  # noqa: E402  (Frametop Settings, the window the page is in)
import game_poses  # noqa: E402
from ft_input_actions import combo_name  # noqa: E402
from PySide6.QtCore import QObject  # noqa: E402
from PySide6.QtGui import QGuiApplication  # noqa: E402
from PySide6.QtQml import QQmlApplicationEngine  # noqa: E402
from PySide6.QtQuick import QQuickItem, QQuickWindow  # noqa: E402,F401  (so items and windows come as theirs)

NOT_SAVED = object()


class View(unittest.TestCase):
    def setUp(self):
        QGuiApplication.instance() or QGuiApplication([])
        self.dir = tempfile.mkdtemp()
        self.path, self.app = os.path.join(self.dir, "poses.conf"), os.path.join(self.dir, "game-app")
        self.conf = {"HANDS_GAME_TILT": "6"}
        self.rules = {}
        self.said = []
        self.then = None

        def edit(change):
            change(self.rules)
        self.v = game_poses.GamePoses(
            read_conf=lambda: dict(self.conf), rules=lambda: self.rules, edit=edit, not_saved=NOT_SAVED,
            bindings=lambda rules: {"29+42+56+1": "release_keys"},
            capture=lambda then, dropped: setattr(self, "then", then), cancel=lambda: setattr(self, "then", None),
            name=combo_name, say=lambda text, problem: self.said.append((text, problem)),
            path=self.path, app_path=self.app)

    def run_game(self, key="steam.app.7", name="Seven"):
        with open(self.app, "w") as f:
            f.write(f"{key}\t{name}\n")
        open(os.path.join(self.dir, gp.IN_GAME), "w").close()

    def test_left_behind(self):
        """A game-app the pointer helper left (SteamVR quit mid-game): no in-game, no game."""
        self.run_game()
        os.remove(os.path.join(self.dir, gp.IN_GAME))
        self.assertEqual(self.v.current, {})
        self.v.addCurrent()
        self.assertEqual(gp.load(self.path), {})

    def test_a_nudge_from_elsewhere_shows(self):
        """A game key's nudge the page hasn't looked at yet, then a slider: the write keeps both, and
        the page shows the nudge."""
        self.run_game()
        self.v.addCurrent()
        self.v.refresh()
        gp.update(lambda games: gp.nudge(games["steam.app.7"], "right", "aim_up"), self.path)
        seen = []
        self.v.changed.connect(lambda: seen.append(1))
        self.v.setValue("steam.app.7", "left", "turn", 4)
        self.assertEqual(gp.load(self.path)["steam.app.7"]["right"][0], 8)
        self.assertEqual(gp.load(self.path)["steam.app.7"]["left"][1], 4)
        self.assertEqual(seen, [1])
        self.v._watch()   # (its own write: nothing more)
        self.assertEqual(seen, [1])

    def test_a_row_going_away_shows_its_value(self):
        """A row the page rebuilds saves its waiting value (flushValue): the page is shown again
        once QML is done tearing the rows down, not in the middle of it."""
        self.run_game()
        self.v.addCurrent()
        self.v.refresh()
        seen = []
        self.v.changed.connect(lambda: seen.append(1))
        self.v.flushValue("steam.app.7", "left", "turn", 5)
        self.assertEqual(gp.load(self.path)["steam.app.7"]["left"][1], 5)
        self.assertEqual(seen, [])
        QGuiApplication.processEvents()
        self.assertEqual(seen, [1])
        # The page gone before the refresh comes (Settings closing): nothing fires on a deleted page.
        parent = QObject()
        self.v.setParent(parent)
        self.v.flushValue("steam.app.7", "left", "turn", 6)
        import contextlib
        import io
        import shiboken6
        shiboken6.delete(parent)
        err = io.StringIO()
        with contextlib.redirect_stderr(err):   # (Qt only prints an error a timer's call raises)
            QGuiApplication.processEvents()
        self.assertNotIn("Error", err.getvalue())
        self.assertEqual(gp.load(self.path)["steam.app.7"]["left"][1], 6)

    def test_no_game(self):
        self.assertEqual(self.v.current, {})
        self.assertEqual(self.v.games, [])
        self.v.addCurrent()
        self.assertEqual(self.said[-1], ("No VR game is running.", True))

    def test_add_set_remove(self):
        self.run_game()
        self.assertEqual(self.v.current, {"key": "steam.app.7", "name": "Seven", "saved": False})
        self.v.addCurrent()
        self.assertTrue(self.v.current["saved"])
        games = self.v.games
        self.assertEqual([(g["key"], g["name"], g["running"]) for g in games], [("steam.app.7", "Seven", True)])
        left = games[0]["hands"][0]
        self.assertEqual((left["side"], [a["value"] for a in left["axes"]]), ("left", [6, 0, 0, 0, 0, 0]))
        self.v.setValue("steam.app.7", "right", "inward", 999)
        self.assertEqual(gp.load(self.path)["steam.app.7"]["right"], [6, 0, 0, 0, 200, 0])
        self.v.setValue("steam.app.7", "middle", "inward", 1)   # not a hand: nothing
        self.v.remove("steam.app.7")
        self.assertEqual(gp.load(self.path), {})
        self.assertIn("back to the Hand pose in games sliders", self.said[-1][0])

    def keys(self):
        return [k for row in self.v.keyRows for k in row["keys"]]

    def test_key_rows(self):
        rows = self.v.keyRows
        self.assertEqual([r["label"] for r in rows][:2] + [rows[-1]["label"]], ["Aim down", "Aim up", "Move right"])
        for row in rows:   # the left hand's, then the right's
            self.assertEqual([gp.parse_action(k["action"])[0] for k in row["keys"]], ["left", "right"])
        self.assertEqual({k["action"] for k in self.keys()}, set(gp.ACTIONS))

    def test_keys(self):
        rows = {r["action"]: r for r in self.keys()}
        self.assertEqual(len(rows), 24)
        self.assertEqual(rows["hand_pose:left:aim_down"]["comboLabel"], "Alt+Meta+W")
        self.assertTrue(self.v.keysDefault)
        self.v.capture("hand_pose:left:aim_down")
        self.assertEqual(self.v.capturing, "hand_pose:left:aim_down")
        self.then("56+125+20")   # Meta+Alt+T
        self.assertEqual(self.v.capturing, "")
        table = self.rules[gp.RULES_KEY]
        self.assertEqual(table["56+125+20"], "hand_pose:left:aim_down")
        self.assertNotIn("56+125+17", table)   # its old combination goes
        self.assertEqual(len(table), 24)
        self.v.capture("hand_pose:right:aim_up")
        self.then("56+125+20")   # the same combination: it moves to this action
        self.assertEqual({r["action"]: r["combo"] for r in self.keys()}["hand_pose:left:aim_down"], "")
        self.v.capture("hand_pose:right:aim_up")
        self.then("17")   # W alone: refused
        self.assertTrue(self.said[-1][1])
        self.assertEqual(self.rules[gp.RULES_KEY]["56+125+20"], "hand_pose:right:aim_up")
        rows = {r["action"]: r for r in self.keys()}
        self.assertEqual((rows["hand_pose:left:aim_down"]["defaultLabel"], rows["hand_pose:left:aim_down"]["isDefault"]),
                         ("Alt+Meta+W", False))
        self.assertTrue(rows["hand_pose:left:aim_up"]["isDefault"])
        self.v.capture("hand_pose:left:aim_up")
        self.then("56+125+17")   # Meta+Alt+W, aim down's default, onto aim up
        self.v.resetKey("hand_pose:left:aim_down")   # its own default back: aim up lets it go
        table = self.rules[gp.RULES_KEY]
        self.assertEqual(table["56+125+17"], "hand_pose:left:aim_down")
        self.assertNotIn("hand_pose:left:aim_up", table.values())
        self.assertEqual(self.said[-1], ("Alt+Meta+W → Left hand: aim down (the default)", False))
        self.v.resetKey("steam_menu")   # not a game key: nothing
        self.assertEqual(table, self.rules[gp.RULES_KEY])
        self.v.capture("hand_pose:left:aim_up")
        self.then("29+42+56+1")   # release_keys' Ctrl+Alt+Shift+Esc: refused, always Frametop's
        self.assertTrue(self.said[-1][1])
        self.assertNotIn("29+42+56+1", self.rules[gp.RULES_KEY])
        self.v.capture("hand_pose:left:aim_up")
        self.v.resetKey("hand_pose:left:aim_up")   # a capture waiting: given up first
        self.assertEqual((self.v.capturing, self.then), ("", None))
        self.v.resetKey("hand_pose:right:aim_up")
        self.assertTrue(self.v.keysDefault)   # every key its default again: no table of its own
        self.assertNotIn(gp.RULES_KEY, self.rules)
        self.v.unbind("hand_pose:right:aim_up")
        self.assertNotIn("hand_pose:right:aim_up", self.rules[gp.RULES_KEY].values())
        self.assertFalse(self.v.keysDefault)
        self.v.resetKeys()
        self.assertTrue(self.v.keysDefault)
        self.v.capture("steam_menu")   # not a game key: no capture
        self.assertEqual(self.v.capturing, "")


def find(item, name):
    """The item with that objectName under this one (a Repeater's delegates have no QObject parent to look from)."""
    if item.objectName() == name:
        return item
    return next((hit for child in item.childItems() if (hit := find(child, name))), None)


class Page(unittest.TestCase):
    def test_page_loads(self):
        app = QGuiApplication.instance() or QGuiApplication([])

        class Done:
            returncode, stdout, stderr = 1, "", ""
        fis.host = lambda *cmd, timeout=20: Done()
        b = fis.Backend()
        b._send = lambda text, to=fis.RELAY: True
        errors = []
        engine = QQmlApplicationEngine()
        engine.warnings.connect(lambda ws: errors.extend(w.toString() for w in ws))
        ft_settings.load(engine, ft_settings.Settings(start="hands", backends={"input": b}))
        if not engine.rootObjects():
            self.skipTest("Frametop Settings didn't load here (no Kirigami?): " + "; ".join(errors[:3]))
        for _ in range(20):
            app.processEvents()
        self.assertEqual([e for e in errors if "GamePoses.qml" in e], [])
        window = engine.rootObjects()[0]
        self.assertEqual(window.findChild(QObject, "gameKeyRows").property("count"), len(gp.NUDGES))
        key = {a: find(window.contentItem(), "gameKey_" + a) for a in gp.ACTIONS}   # (every key is there, with its text)
        self.assertEqual(key["hand_pose:left:aim_down"].property("text"), "Alt+Meta+W")
        self.assertEqual(key["hand_pose:right:aim_down"].property("text"), "Shift+Meta+W")
        aim = "hand_pose:left:aim_down"
        shown = lambda: [find(window.contentItem(), w + aim).property("visible") for w in ("gameKeyClear_", "gameKeyDefault_")]
        self.assertEqual(shown(), [False, False])
        b.gamePoses._capturing = aim   # clicked: its "no key" shows with "Press keys…"
        b.gamePoses.keysChanged.emit()
        app.processEvents()
        self.assertEqual((find(window.contentItem(), "gameKey_" + aim).property("text"), shown()), ("Press keys…", [True, False]))
        b.gamePoses.unbind(aim)
        app.processEvents()
        self.assertEqual((find(window.contentItem(), "gameKey_" + aim).property("text"), shown()), ("None", [False, True]))
        self.assertIsNotNone(window.findChild(QObject, "gamePoseNone"))


if __name__ == "__main__":
    unittest.main()
