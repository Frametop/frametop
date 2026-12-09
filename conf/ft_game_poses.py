"""ft_game_poses: each VR game's own hand pose (user, 2026-12-09: "the ability to apply offsets per
game so users can correct for issues themselves").

A hand held as a game's controller (pointer/driver/hands/heldpose.h) is trimmed by frametop.conf's
HANDS_GAME_* for every game. Games hold their controllers differently, so a game can have a trim of
its own for each hand, which replaces the global one while that game runs (user: "Replace global").
The ft_pointer driver reads them (pointer/driver/hands/gamepose.h, the same format), the input
relay's game keys nudge them (input/game_pose_keys.py), and Frametop Settings' Hands page shows and
edits them (input-settings/game_poses.py).

The file, ~/.config/frametop/hand-game-poses.conf, one game a line:

    APPKEY L tilt turn roll forward inward up R tilt turn roll forward inward up NAME...

APPKEY is SteamVR's app key (steam.app.620980), NAME the game's name as SteamVR has it (the rest of
the line). Each hand's six numbers mean what HANDS_GAME_TILT ... HANDS_GAME_UP mean, in that hand's
own mirrored sense: degrees up, inward, the top outward, then millimetres forward, inward (toward
the other hand) and toward the thumb. Lines starting with # and lines that don't parse are skipped,
and a write leaves them out. APPKEY is printable ASCII; a number is plain decimal ("-12", "2.5": no
exponent, no hex, no "_"), so gamepose.h reads every line exactly as this does.

The pointer helper says which game runs in $XDG_RUNTIME_DIR/frametop-hands/game-app ("APPKEY\\tNAME",
there while a VR game on the Frame is SteamVR's scene app). It counts only while the relay's in-game
flag beside it is there, as the driver reads it: one a helper left behind names no game. Writers
change the file under its lock (update). Standard library only.
"""
import math
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ft_store  # noqa: E402  (the file's lock, and writes flushed to disk and renamed over it)

PATH = os.path.join(os.path.expanduser("~"), ".config", "frametop", "hand-game-poses.conf")
GAME_APP = os.path.join(os.environ.get("XDG_RUNTIME_DIR") or f"/run/user/{os.getuid()}", "frametop-hands", "game-app")
IN_GAME = "in-game"  # the relay's flag, beside GAME_APP: a VR game runs (game_pause.py)
HEADER = ("# Frametop's hand pose for each VR game (conf/ft_game_poses.py says how it reads). Frametop Settings'\n"
          "# Hands page and the game keys write it; the ft_pointer driver reads it at once. A write keeps\n"
          "# only the lines it can read: comments and lines it can't read go.\n")

# The trim's axes, in the file's and heldpose.h's order, with frametop.conf's global key for each.
AXES = ("tilt", "turn", "roll", "forward", "inward", "up")
CONF_KEYS = ("HANDS_GAME_TILT", "HANDS_GAME_TURN", "HANDS_GAME_ROLL", "HANDS_GAME_FORWARD", "HANDS_GAME_INWARD",
             "HANDS_GAME_UP")
ANGLES = ("tilt", "turn", "roll")
ANGLE_RANGE = 180  # degrees either way, as the Hands page's sliders
MOVE_RANGE = 200   # millimetres either way
SIDES = ("left", "right")

# One key press (user, 2026-12-09: "2° / 5 mm").
STEP_DEG = 2
STEP_MM = 5

# What a game key does, as the wearer sees it: the axis, its step, and whether + is the hand's own
# mirrored sense (inward, the top outward), which is the wearer's left on the right hand and the
# wearer's right on the left hand. W/S push the aim down and up as a stick pushed forward does.
NUDGES = {
    "aim_down": ("tilt", -STEP_DEG, False), "aim_up": ("tilt", STEP_DEG, False),
    "aim_left": ("turn", STEP_DEG, True), "aim_right": ("turn", -STEP_DEG, True),
    "roll_left": ("roll", -STEP_DEG, True), "roll_right": ("roll", STEP_DEG, True),
    "move_down": ("up", -STEP_MM, False), "move_up": ("up", STEP_MM, False),
    "move_back": ("forward", -STEP_MM, False), "move_forward": ("forward", STEP_MM, False),
    "move_left": ("inward", STEP_MM, True), "move_right": ("inward", -STEP_MM, True),
}
NUDGE_LABELS = {
    "aim_down": "aim down", "aim_up": "aim up", "aim_left": "aim left", "aim_right": "aim right",
    "roll_left": "roll left", "roll_right": "roll right", "move_down": "move down", "move_up": "move up",
    "move_back": "move back", "move_forward": "move forward", "move_left": "move left", "move_right": "move right",
}

# The game keys' actions: "hand_pose:SIDE:NUDGE".
ACTION = "hand_pose:"
ACTIONS = tuple(f"{ACTION}{side}:{n}" for side in SIDES for n in NUDGES)

# The input rules' table of game keys ({combo: action}, combinations as key_bindings writes them).
# They work only while a VR game runs, and come before key_bindings then (user, 2026-12-09: "only
# active during VR games and take priority as bindings"). Meta+Alt moves the left hand, Meta+Shift
# the right: W/S aim down and up, A/D left and right, Q/E roll, Z/C move down and up, comma and
# period back and forward, R/F left and right.
RULES_KEY = "game_key_bindings"
_KEYS = {"aim_down": 17, "aim_up": 31, "aim_left": 30, "aim_right": 32, "roll_left": 16, "roll_right": 18,
         "move_down": 44, "move_up": 46, "move_back": 51, "move_forward": 52, "move_left": 19, "move_right": 33}
_SIDE_MODS = {"left": "56+125", "right": "42+125"}  # Meta+Alt, Meta+Shift (folded, sorted, as combos are)
DEFAULT_BINDINGS = {f"{_SIDE_MODS[side]}+{code}": f"{ACTION}{side}:{n}" for side in SIDES for n, code in _KEYS.items()}
DEFAULT_COMBOS = {a: c for c, a in DEFAULT_BINDINGS.items()}  # each action's own default combination


def parse_action(action):
    """(side, nudge) of a game key's action, or None if it isn't one."""
    if not isinstance(action, str) or not action.startswith(ACTION):
        return None
    side, _, nudge = action[len(ACTION):].partition(":")
    return (side, nudge) if side in SIDES and nudge in NUDGES else None


def action_label(action):
    parsed = parse_action(action)
    if not parsed:
        return str(action)
    side, nudge = parsed
    return f"{side.capitalize()} hand: {NUDGE_LABELS[nudge]}"


def bindings(rules):
    """The rules' game keys, or the defaults when they have no table of their own (an empty one
    counts as their own). Entries that aren't a game key's action are left out."""
    table = rules.get(RULES_KEY) if isinstance(rules, dict) else None
    if not isinstance(table, dict):
        return dict(DEFAULT_BINDINGS)
    return {c: a for c, a in table.items() if isinstance(c, str) and parse_action(a)}


def _limit(axis, value):
    far = ANGLE_RANGE if axis in ANGLES else MOVE_RANGE
    return max(-far, min(far, value))


_SPACE = " \t\n\v\f\r"   # ASCII whitespace only: C++'s isspace in the "C" locale, not str.split's
_WORDS = re.compile(f"[{re.escape(_SPACE)}]+")
_DECIMAL = re.compile(r"[+-]?(?:[0-9]+\.?[0-9]*|\.[0-9]+)")


def _number(text):
    """A plain decimal (_DECIMAL, as gamepose.h's Number takes them), or ValueError."""
    if not _DECIMAL.fullmatch(text):
        raise ValueError(text)
    v = float(text)
    if not math.isfinite(v):   # (400 nines: gamepose.h's Number says no too)
        raise ValueError(text)
    return v


def parse(text):
    """{appkey: {"name": str, "left": [6 numbers], "right": [6 numbers]}} from the file's text. A
    later line for a game replaces an earlier one; values past the ranges are held at them."""
    games = {}
    for line in (text or "").split("\n"):   # (lines and words as gamepose.h's getline and >> split them)
        parts = _WORDS.split(line.strip(_SPACE))
        if not parts or not app_key_ok(parts[0]) or len(parts) < 15 or parts[1] != "L" or parts[8] != "R":
            continue
        try:
            left = [_limit(a, _number(v)) for a, v in zip(AXES, parts[2:8])]
            right = [_limit(a, _number(v)) for a, v in zip(AXES, parts[9:15])]
        except ValueError:
            continue
        games[parts[0]] = {"name": " ".join(parts[15:]), "left": left, "right": right}
    return games


def _num(v):
    """v as _DECIMAL reads it: no exponent (values are within the ranges), up to 6 decimals."""
    text = f"{v:.6f}".rstrip("0").rstrip(".")
    return "0" if text in ("-0", "") else text


def format_games(games):
    lines = [HEADER.rstrip("\n")]
    for key in sorted(games, key=lambda k: (games[k].get("name") or k).casefold()):
        g = games[key]
        name = " ".join(str(g.get("name") or "").split())  # one line, no tabs
        lines.append(" ".join([key, "L", *map(_num, g["left"]), "R", *map(_num, g["right"])] + ([name] if name else [])))
    return "\n".join(lines) + "\n"


def app_key_ok(key):
    """Whether an app key can be a line's first word: printable ASCII, no spaces, not a comment
    (gamepose.h's KeyOk)."""
    return bool(key) and all("!" <= c <= "~" for c in key) and not key.startswith("#")


def _read(path):
    """The file's games; {} when there's no file, OSError when it's there and doesn't read. A byte
    that isn't UTF-8 reads as U+FFFD: a damaged name never stops a nudge."""
    try:   # (newline="": a lone CR stays in its line, as getline leaves it)
        with open(path or PATH, encoding="utf-8", errors="replace", newline="") as f:
            return parse(f.read())
    except FileNotFoundError:
        return {}


def load(path=None):
    """The games, to show: {} when the file doesn't read. A writer uses update, never this."""
    try:
        return _read(path)
    except OSError:
        return {}


def update(change, path=None, timeout=10.0):
    """Change the games under the file's lock: change(games) edits them in place and returns
    False to leave the file as it is. The file is read strictly, so one that is there but doesn't
    read is an OSError and isn't written over; ft_store.StoreError when the lock is kept past
    timeout seconds. Written whole, flushed, then renamed over: the driver never reads half a file.
    Returns the file's os.stat as written, taken under the lock, or None when it wasn't written."""
    path = path or PATH
    with ft_store.locked(path, timeout):
        games = _read(path)
        if change(games) is False:
            return None
        ft_store.write_text(path, format_games(games))
        return os.stat(path)


def global_trim(conf):
    """frametop.conf's HANDS_GAME_* as a hand's six numbers (0 for one missing or not a number)."""
    out = []
    for axis, key in zip(AXES, CONF_KEYS):
        try:
            v = _number(str(conf.get(key) or "0").strip() or "0")
        except ValueError:
            v = 0
        out.append(_limit(axis, v))
    return out


def current_game(path=None):
    """(appkey, name) of the VR game the pointer helper says runs, or None (none named, or the
    relay's in-game flag isn't there: a game-app file left behind)."""
    path = path or GAME_APP
    if not os.path.exists(os.path.join(os.path.dirname(path), IN_GAME)):
        return None
    try:
        with open(path, encoding="utf-8", errors="replace", newline="") as f:
            first = f.read().split("\n", 1)[0]   # (as gamepose.h's GameAppKey takes it)
    except OSError:
        return None
    key, _, name = first.partition("\t")
    return (key, name.strip()) if app_key_ok(key) else None


def ensure(games, key, name, seed):
    """The game's entry, made from seed (a hand's six numbers, both hands alike) if it has none: a
    new entry starts where the global trim is, so nothing jumps."""
    if key not in games:
        games[key] = {"name": name or "", "left": list(seed), "right": list(seed)}
    elif name:
        games[key]["name"] = name
    return games[key]


def nudge(entry, side, which):
    """Move one hand of an entry by one step (NUDGES), in place: (axis, the new value)."""
    axis, step, mirrored = NUDGES[which]
    i = AXES.index(axis)
    if mirrored and side == "left":
        step = -step
    entry[side][i] = _limit(axis, entry[side][i] + step)
    return axis, entry[side][i]


def set_value(entry, side, axis, value):
    """Set one hand's axis, held within its range, in place."""
    entry[side][AXES.index(axis)] = _limit(axis, value)
