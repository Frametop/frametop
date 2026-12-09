"""The game keys: a keyboard's key combinations that nudge each hand's pose in the VR game that runs
(conf/ft_game_poses.py), so a wearer with a Bluetooth keyboard can fix a game's laser or held item
without leaving it (user, 2026-12-09).

The input relay (input-relay.py) asks for_combo() before its own key combinations (all but
release_keys, the way out of stuck keys), and only while a VR game the pointer helper names runs:
the game keys come first then (Meta+Shift+D nudges the right hand, not desktopless).
They work while Frametop is paused for the game. A nudge saves the game's line in
~/.config/frametop/hand-game-poses.conf; a game with none starts from frametop.conf's HANDS_GAME_*,
so nothing jumps. The ft_pointer driver reads it within a quarter of a second.

Plain Python with what it reads handed in (read_conf, the paths); input/test/keys-test.py runs it in
the relay, and conf/test/game-poses-test.py checks the file and the nudges.
"""
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "conf"))
import ft_game_poses  # noqa: E402
import ft_store  # noqa: E402


# How long a nudge waits for the file's lock (Settings writing it): the relay's keys wait with it.
LOCK_WAIT = 0.3


def is_action(action):
    return ft_game_poses.parse_action(action) is not None


class GameKeys:
    """read_conf(): frametop.conf as a dict. log(text): the relay's log."""

    def __init__(self, read_conf, log, poses_path=None, app_path=None):
        self._read_conf, self._log = read_conf, log
        self._poses_path, self._app_path = poses_path, app_path
        self._table = dict(ft_game_poses.DEFAULT_BINDINGS)

    def set_rules(self, rules):
        """The input rules were read (again): their game keys, or the defaults."""
        self._table = ft_game_poses.bindings(rules)

    def for_combo(self, combo, in_game):
        """The game key's action for a combination, or None: none bound, or no VR game the pointer
        helper names (a PC game over Steam Link has none: its combinations stay theirs)."""
        action = self._table.get(combo) if in_game else None
        return action if action and ft_game_poses.current_game(self._app_path) else None

    def nudge(self, action):
        """Move a hand of the running game's pose a step and save it. Returns what it did, for the log."""
        parsed = ft_game_poses.parse_action(action)
        if not parsed:
            return f"{action}: not a game key"
        game = ft_game_poses.current_game(self._app_path)
        if not game:
            return f"{action}: no VR game named by the pointer helper (game-app): nothing nudged"
        side, which = parsed
        key, name = game
        seed = ft_game_poses.global_trim(self._read_conf())
        done = []

        def change(games):
            done.extend(ft_game_poses.nudge(ft_game_poses.ensure(games, key, name, seed), side, which))
        try:
            ft_game_poses.update(change, self._poses_path, LOCK_WAIT)
        except (OSError, ft_store.StoreError) as e:
            return f"{action}: couldn't save the game's hand pose (nothing changed): {e}"
        axis, value = done
        return f"{ft_game_poses.action_label(action)} in {name or key}: {side} {axis} {value:g}"
