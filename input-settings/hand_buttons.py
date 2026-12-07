"""Frametop Settings' Hand buttons (HandButtons.qml, on the Hands page): which finger chord presses
which button on the hand controllers in VR games, and whether there are any (HANDS_CONTROLLERS).

The ft_pointer driver puts each tracked hand into SteamVR as a Frame controller while Frametop is
paused for a game, and reads the chords' buttons from ~/.config/frametop/hand-buttons.conf once a
second (pointer/driver/hands/README.md). This module reads and writes that file the way the
driver's parser reads it (pointer/driver/hands/buttonmap.h): plain functions for the file, and
HandButtons, the page's object ("backend.handButtons"), which reads and writes frametop.conf and
tells the relay only through what ft_input_settings' Backend hands it, so it runs without a relay
in input-settings/test/test_hand_buttons.py.

The page sets chords for both hands at once. Lines for one hand (left. or right.) and comments
written by hand stay in the file; the page says when there are any.
"""
import os
import re
import tempfile

from PySide6.QtCore import Property, QObject, Signal, Slot

PATH = os.path.join(os.path.expanduser("~"), ".config", "frametop", "hand-buttons.conf")
CONF_KEY = "HANDS_CONTROLLERS"  # frametop.conf: 1 = on, off by default (input/game_pause.py)
FINGERS = ("index", "middle", "ring", "little")
FIST = "fist"
STICK = "stick"

# The page's rows: each chord, by what touches the thumb.
CHORDS = (
    ("index", "Index to thumb"),
    ("middle", "Middle to thumb"),
    ("ring", "Ring to thumb"),
    ("little", "Pinky to thumb"),
    ("index+middle", "Index + middle to thumb"),
    ("middle+ring", "Middle + ring to thumb"),
    ("ring+little", "Ring + pinky to thumb"),
    ("index+middle+ring", "Index + middle + ring to thumb"),
    (FIST, "Fist"),
)
# The buttons a chord can press, as both hands' lines name them (buttonmap.h kBtnNames).
BUTTONS = (
    ("none", "Nothing"),
    ("trigger", "Trigger"),
    ("grip", "Grip"),
    ("primary", "A (right) / X (left)"),
    ("secondary", "B (right) / Y (left)"),
    ("menu", "Menu (right) / View (left)"),
    ("bumper", "Bumper"),
    (STICK, "Thumbstick: hold and move the hand"),
    ("thumbstick", "Thumbstick click"),
    ("system", "Steam button"),
)
# buttonmap.h's kDefaultMap; test_hand_buttons.py checks the two agree.
DEFAULTS = {
    "index": "trigger",
    FIST: "grip",
    "middle": "primary",
    "ring": "secondary",
    "little": "menu",
    "index+middle": STICK,
    "middle+ring": "bumper",
}
HEADER = ("# Frametop's hand controllers: which finger chord presses which button in VR games.\n"
          "# Frametop Settings' Hands page writes it; pointer/driver/hands/README.md says how it reads.\n")
_LINE = re.compile(r"^\s*(?:(left|right)\.)?\s*([a-z+\s]+?)\s*=\s*([a-z_]+)\s*$")


def chord_of(text):
    """A chord as the file says it ("Pinky + index", "fist") in the page's spelling
    ("index+little"); None when it isn't one."""
    text = text.strip().lower()
    if text == FIST:
        return FIST
    fingers = [f.strip() for f in text.split("+")]
    fingers = ["little" if f == "pinky" else f for f in fingers]
    if not fingers or any(f not in FINGERS for f in fingers) or len(set(fingers)) != len(fingers):
        return None
    return "+".join(sorted(fingers, key=FINGERS.index))


def _parse(line):
    """(side, chord, button) of a mapping line, side None for both hands; None for anything else
    (comments, blank lines, lines the driver skips)."""
    m = _LINE.match(line.split("#", 1)[0].lower())
    if not m:
        return None
    chord = chord_of(m.group(2))
    return (m.group(1), chord, m.group(3)) if chord else None


def read(text):
    """Both hands' map from the file's text, over the defaults: {chord: button}. A later line for a
    chord replaces an earlier one, and one chord per hand is the stick (a later stick takes it)."""
    out = dict(DEFAULTS)
    known = {b for b, _ in BUTTONS}
    for line in text.splitlines():
        parsed = _parse(line)
        if not parsed or parsed[0] or parsed[2] not in known or (parsed[1] == FIST and parsed[2] == STICK):
            continue
        _, chord, button = parsed
        if button == STICK:
            out = {c: ("none" if b == STICK else b) for c, b in out.items()}
        out[chord] = button
    return out


def one_handed(text):
    """Whether the file has lines for one hand only (written by hand: the page doesn't show them)."""
    return any((p := _parse(line)) and p[0] for line in text.splitlines())


def put(text, chord, button):
    """The file's text with chord pressing button on both hands: earlier both-hands lines for that
    chord go, and so does another chord's stick when this one is the stick (it's written as none).
    Comments and one-hand lines stay. ValueError for a chord or button the page doesn't have."""
    chord = chord_of(chord)
    if chord is None or button not in {b for b, _ in BUTTONS} or (chord == FIST and button == STICK):
        raise ValueError(f"{chord} = {button}")
    current = read(text)
    lines = [line for line in (text or HEADER).splitlines()
             if not ((p := _parse(line)) and p[0] is None and (p[1] == chord or (button == STICK and p[2] == STICK)))]
    if button == STICK:
        lines += [f"{c} = none" for c, b in current.items() if b == STICK and c != chord]
    lines.append(f"{chord} = {button}")
    return "\n".join(lines) + "\n"


def load(path=None):
    try:
        with open(path or PATH) as f:
            return f.read()
    except OSError:
        return ""


def save(text, path=None):
    """Write it whole, by a rename: the driver never reads half a file."""
    path = path or PATH
    os.makedirs(os.path.dirname(path), exist_ok=True)
    fd, tmp = tempfile.mkstemp(dir=os.path.dirname(path), prefix=".hand-buttons.")
    try:
        with os.fdopen(fd, "w") as f:
            f.write(text)
        os.replace(tmp, path)
    except BaseException:
        os.unlink(tmp)
        raise


class HandButtons(QObject):
    """The page's state. read_conf() reads frametop.conf, write_conf(key, value) sets one of its
    keys, reload() tells the relay to read it again, say(text, problem) speaks in the window."""
    changed = Signal()

    def __init__(self, read_conf, write_conf, reload, say, path=None, parent=None):
        super().__init__(parent)
        self._read_conf, self._write_conf, self._reload, self._say = read_conf, write_conf, reload, say
        self._path = path

    @Property(bool, notify=changed)
    def on(self):
        return self._read_conf().get(CONF_KEY, "0") == "1"

    @Slot(bool)
    def setOn(self, on):
        self._write_conf(CONF_KEY, "1" if on else "0")
        self._reload()
        self.changed.emit()
        self._say(f"Hand controllers in games: {'on' if on else 'off'}", False)

    @Property("QVariantList", constant=True)
    def buttons(self):
        return [{"value": b, "label": label} for b, label in BUTTONS]

    @Property("QVariantList", notify=changed)
    def rows(self):
        """One per chord: {chord, label, button, index (in buttons), stickOk}."""
        current = read(load(self._path))
        order = [b for b, _ in BUTTONS]
        return [{"chord": c, "label": label, "button": current.get(c, "none"),
                 "index": order.index(current.get(c, "none")), "stickOk": c != FIST} for c, label in CHORDS]

    @Property(bool, notify=changed)
    def oneHanded(self):
        return one_handed(load(self._path))

    @Slot(str, str)
    def setButton(self, chord, button):
        try:
            save(put(load(self._path), chord, button), self._path)
        except ValueError:
            self._say("A fist can't be the thumbstick." if button == STICK else "That isn't a chord or a button.", True)
        except OSError as e:
            self._say(f"Couldn't save the hand buttons: {e.strerror}", True)
        self.changed.emit()

    @Slot()
    def resetButtons(self):
        """Back to the defaults: the file goes (one-hand lines too)."""
        try:
            os.remove(self._path or PATH)
        except FileNotFoundError:
            pass
        except OSError as e:
            self._say(f"Couldn't reset the hand buttons: {e.strerror}", True)
        self.changed.emit()
        self._say("Hand buttons: the defaults", False)

    @Slot()
    def refresh(self):
        self.changed.emit()
