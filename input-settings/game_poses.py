"""Frametop Settings' Hand pose per game (GamePoses.qml, on the Hands page): each VR game's own hand
pose (conf/ft_game_poses.py), which replaces the Hand pose in games sliders' (HANDS_GAME_*) while that
game runs, and the game keys that nudge it from a keyboard during the game (the input rules'
"game_key_bindings", input/game_pose_keys.py).

GamePoses is the page's object ("backend.gamePoses"). It reads frametop.conf, edits the rules,
captures key combinations, names them and speaks in the window only through what ft_input_settings'
Backend hands it, so input-settings/test/test_game_poses.py runs it without a relay. It changes the
poses file under the file's lock (ft_game_poses.update), as the relay's game keys do.
"""
import os
import sys

from PySide6.QtCore import Property, QObject, QTimer, Signal, Slot

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "conf"))
import ft_game_poses as gp  # noqa: E402
import ft_store  # noqa: E402
from ft_input_actions import releases  # noqa: E402  (whether a combination is release_keys', as the relay reads it)

# Each axis on the page: label, what + is, unit, how far either way (as the Hand pose in games rows).
AXES = (
    ("tilt", "Tilt", "up", "°", gp.ANGLE_RANGE),
    ("turn", "Turn", "inward", "°", gp.ANGLE_RANGE),
    ("roll", "Roll", "top outward", "°", gp.ANGLE_RANGE),
    ("forward", "Forward", "forward", "mm", gp.MOVE_RANGE),
    ("inward", "Sideways", "inward", "mm", gp.MOVE_RANGE),
    ("up", "Up", "up", "mm", gp.MOVE_RANGE),
)
WATCH_MS = 1000  # the file and the running game, read again this often while Settings runs


def _stamp(path):
    """What tells a rewrite: a rename brings a new inode, even within one clock tick at the same size."""
    try:
        st = os.stat(path)
        return st.st_ino, st.st_mtime_ns, st.st_size
    except OSError:
        return None


def key_rows(table, name):
    """One row per nudge, in ft_game_poses.NUDGES' order: {label, keys}, keys the left hand's and the
    right's: {action, label, combo, comboLabel, defaultLabel, isDefault}, combo "" when no combination does it (the first one, by name, when several
    do); isDefault when it's the action's default combination."""
    by_action = {}
    for combo, action in sorted(table.items(), key=lambda e: name(e[0]).casefold()):
        by_action.setdefault(action, combo)

    def key(a):
        return {"action": a, "label": gp.action_label(a), "combo": by_action.get(a, ""),
                "comboLabel": name(by_action[a]) if a in by_action else "",
                "defaultLabel": name(gp.DEFAULT_COMBOS[a]),
                "isDefault": by_action.get(a) == gp.DEFAULT_COMBOS[a]}
    return [{"label": label.capitalize(), "keys": [key(f"{gp.ACTION}{side}:{nudge}") for side in gp.SIDES]}
            for nudge, label in gp.NUDGE_LABELS.items()]


def bind(rules, combo, action):
    """The rules with combo doing action among the game keys, in place: a file with no table of its
    own starts from the defaults, the combination's earlier action goes, and so do the action's
    other combinations (one each, as the page shows them)."""
    table = {c: a for c, a in gp.bindings(rules).items() if a != action}
    table[combo] = action
    _put(rules, table)


def unbind(rules, action):
    _put(rules, {c: a for c, a in gp.bindings(rules).items() if a != action})


def _put(rules, table):
    """The game keys' table into the rules, or none of their own when it's the defaults: a later
    Frametop's defaults reach them then."""
    if table == gp.DEFAULT_BINDINGS:
        rules.pop(gp.RULES_KEY, None)
    else:
        rules[gp.RULES_KEY] = table


class GamePoses(QObject):
    """read_conf(): frametop.conf as a dict. rules(): the input rules as they read now. edit(change):
    change them under the file's lock and tell the relay (Backend._edit_rules), returning not_saved
    when that failed. bindings(rules): their key combinations as the relay reads them.
    capture(then, dropped) takes the next key combination pressed on any keyboard, cancel() gives
    that up. name(combo) says a combination. say(text, is_error) shows a line."""
    changed = Signal()       # the games or the running game
    keysChanged = Signal()   # the game keys, or which one is being captured

    def __init__(self, read_conf, rules, edit, not_saved, bindings, capture, cancel, name, say, path=None,
                 app_path=None, parent=None):
        super().__init__(parent)
        self._read_conf, self._rules, self._edit, self._not_saved = read_conf, rules, edit, not_saved
        self._bindings = bindings
        self._capture, self._cancel, self._name, self._say = capture, cancel, name, say
        self._path, self._app_path = path, app_path
        self._capturing = ""
        self._seen = self._stamps()
        self._timer = QTimer(self, interval=WATCH_MS, timeout=self._watch)
        self._timer.start()

    def _stamps(self):
        app = self._app_path or gp.GAME_APP
        return (_stamp(self._path or gp.PATH), _stamp(app),
                _stamp(os.path.join(os.path.dirname(app), gp.IN_GAME)))

    def _watch(self):
        """A game key's nudge or a game starting or ending: the page shows it."""
        now = self._stamps()
        if now != self._seen:
            self._seen = now
            self.changed.emit()

    def _update(self, change, refresh=False):
        """Change the poses file (ft_game_poses.update). True when it was written. A change from
        elsewhere since the page last looked (a game key's nudge) is shown now: the write keeps it,
        and the page's rows would miss it otherwise. Looked at under the file's lock, and the page
        takes the file as written there, so a nudge just after isn't taken for our own write.
        refresh: the page shows it whatever happened, once the caller is done (a row going away)."""
        result, before = [], []

        def run(games):
            before.append(self._stamps())
            result.append(change(games))
            return result[0]
        try:
            st = gp.update(run, self._path)
        except (OSError, ft_store.StoreError) as e:
            self._say(f"Couldn't save the game's hand pose: {getattr(e, 'strerror', None) or e}", True)
            return False
        missed = before[0] != self._seen
        mine = (st.st_ino, st.st_mtime_ns, st.st_size) if st else before[0][0]
        self._seen = (mine,) + before[0][1:]   # (our own write: the rows the page shows already say it)
        if refresh and (st or missed):
            # (not while QML is tearing the rows down; and never once the page itself is gone)
            QTimer.singleShot(0, self, self.changed.emit)
        elif missed:
            self.changed.emit()
        return result[0] is not False

    @Slot()
    def refresh(self):
        self._seen = self._stamps()
        self.changed.emit()
        self.keysChanged.emit()

    @Property("QVariant", notify=changed)
    def current(self):
        """The VR game running now: {key, name, saved}, or {} for none."""
        game = gp.current_game(self._app_path)
        if not game:
            return {}
        return {"key": game[0], "name": game[1] or game[0], "saved": game[0] in gp.load(self._path)}

    @Property("QVariantList", notify=changed)
    def games(self):
        """The games with a pose of their own, by name: {key, name, running, hands: [{side, label,
        axes: [{axis, label, plus, unit, range, value}]}]}."""
        running = gp.current_game(self._app_path)
        out = []
        for key, g in sorted(gp.load(self._path).items(), key=lambda e: (e[1]["name"] or e[0]).casefold()):
            hands = [{"side": side, "label": f"{side.capitalize()} hand",
                      "axes": [{"axis": axis, "label": label, "plus": plus, "unit": unit, "range": far,
                                "value": round(g[side][i])} for i, (axis, label, plus, unit, far) in enumerate(AXES)]}
                     for side in gp.SIDES]
            out.append({"key": key, "name": g["name"] or key, "running": bool(running and running[0] == key),
                        "hands": hands})
        return out

    @Slot()
    def addCurrent(self):
        """Give the running game a pose of its own, starting where the Hand pose in games sliders are."""
        game = gp.current_game(self._app_path)
        if not game:
            self._say("No VR game is running.", True)
            return
        seed = gp.global_trim(self._read_conf())

        def change(games):
            gp.ensure(games, game[0], game[1], seed)
        if self._update(change):
            self.changed.emit()
            self._say(f"{game[1] or game[0]} has its own hand pose now", False)

    @Slot(str, str, str, int)
    def setValue(self, key, side, axis, value):
        # (no changed: the page already shows it, and new rows would take the focus from a slider mid-drag)
        self._set(key, side, axis, value, False)

    @Slot(str, str, str, int)
    def flushValue(self, key, side, axis, value):
        """A row going away (the page rebuilding it) saves the value still waiting to go: the
        rebuilt rows are read before it lands, so the page is shown again once it has."""
        self._set(key, side, axis, value, True)

    def _set(self, key, side, axis, value, refresh):
        if side not in gp.SIDES or axis not in gp.AXES:
            return

        def change(games):
            if key not in games:
                return False
            gp.set_value(games[key], side, axis, value)
        self._update(change, refresh)

    @Slot(str)
    def remove(self, key):
        gone = []

        def change(games):
            if key not in games:
                return False
            gone.append(games.pop(key))
        if self._update(change):
            self.changed.emit()
            self._say(f"{gone[0]['name'] or key}: back to the Hand pose in games sliders", False)

    # --- the game keys ---
    @Property("QVariantList", notify=keysChanged)
    def keyRows(self):
        return key_rows(gp.bindings(self._rules()), self._name)

    @Property(bool, notify=keysChanged)
    def keysDefault(self):
        return gp.bindings(self._rules()) == gp.DEFAULT_BINDINGS

    @Property(str, notify=keysChanged)
    def capturing(self):
        """The action a key combination is being captured for ("" for none)."""
        return self._capturing

    @Slot(str)
    def capture(self, action):
        if not gp.parse_action(action):
            return
        self._capture(lambda combo: self._captured(action, combo), self._dropped)
        self._capturing = action   # (after: taking a capture drops this page's earlier one)
        self.keysChanged.emit()

    def _captured(self, action, combo):
        self._capturing = ""
        if "+" not in combo:
            self._say("A game key needs a modifier with it (Meta+Alt+W): a lone key would reach the game.", True)
        elif releases(combo, self._bindings(self._rules())):
            self._say(f"{self._name(combo)} lets go of every key, for one stuck too: it always stays Frametop's.", True)
        elif self._edit(lambda rules: bind(rules, combo, action)) is not self._not_saved:
            self._say(f"{self._name(combo)} → {gp.action_label(action)} (in VR games)", False)
        self.keysChanged.emit()

    def _dropped(self):
        self._capturing = ""
        self.keysChanged.emit()

    @Slot()
    def cancelCapture(self):
        if self._capturing:
            self._cancel()
            self._dropped()

    @Slot(str)
    def unbind(self, action):
        self.cancelCapture()   # (a capture still waiting would bind it again)
        if self._edit(lambda rules: unbind(rules, action)) is not self._not_saved:
            self._say(f"{gp.action_label(action)}: no key", False)
        self.keysChanged.emit()

    @Slot(str)
    def resetKey(self, action):
        """The action's default combination back (bind: whatever else had it lets it go)."""
        combo = gp.DEFAULT_COMBOS.get(action)
        if combo is None:
            return
        self.cancelCapture()
        if self._edit(lambda rules: bind(rules, combo, action)) is not self._not_saved:
            self._say(f"{self._name(combo)} → {gp.action_label(action)} (the default)", False)
        self.keysChanged.emit()

    @Slot()
    def resetKeys(self):
        self.cancelCapture()
        if self._edit(lambda rules: rules.pop(gp.RULES_KEY, None)) is not self._not_saved:
            self._say("Game keys: back to the defaults", False)
        self.keysChanged.emit()
