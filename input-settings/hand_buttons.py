"""Frametop Settings' Hand buttons (HandButtons.qml, on the Hands page): which finger chord presses
which button on the hand controllers, and whether there are any (HANDS_CONTROLLERS, on by default).

The ft_pointer driver puts each tracked hand into SteamVR as a Frame controller whenever hand
tracking runs, and reads the chords' buttons from ~/.config/frametop/hand-buttons.conf once a
second (pointer/driver/hands/README.md). This module reads and writes that file the way the
driver's parser reads it (pointer/driver/hands/buttonmap.h): plain functions for the file, and
HandButtons, the page's object ("backend.handButtons"), which reads and writes frametop.conf and
tells the relay only through what ft_input_settings' Backend hands it, so it runs without a relay
in input-settings/test/test_hand_buttons.py.

Its Hand pose in games: the trim of a hand held as a game's controller (HANDS_GAME_TILT, _TURN, _ROLL
in degrees, HANDS_GAME_FORWARD, _INWARD, _UP in millimetres, in frametop.conf; the driver reads them
within a second: pointer/driver/hands/heldpose.h),
and the pose guide, arrows on each hand controller while the page shows it (pointer/helper/poseguide.h,
up while $XDG_RUNTIME_DIR/frametop-hands/pose-guide is there and fresh: kept fresh here, removed when
it's switched off or Settings quits).

Its Touches meet switch: whether a thumb touching a finger is bent so the two tips meet on an avatar's
hand too (HANDS_TOUCH_MEET, on by default; the driver reads it within a second:
pointer/driver/hands/touch.h).

Its Mapped chords rows: what a chord does when the Controllers page maps its button to a Frametop action,
outside games and in them (conf/ft_hand_chords.py; the relay tells the pointer helper on its reload).

The page sets chords for both hands at once. Lines for one hand (left. or right.) and comments
written by hand stay in the file; the page says when there are any.
"""
import os
import re
import tempfile
import time

import ft_hand_chords  # (conf/, on the path from ft_input_settings.py)
from PySide6.QtCore import Property, QCoreApplication, QObject, QTimer, Signal, Slot

PATH = os.path.join(os.path.expanduser("~"), ".config", "frametop", "hand-buttons.conf")
CONF_KEY = "HANDS_CONTROLLERS"  # frametop.conf: 0 = off, on by default (input/game_pause.py)
TOUCH_KEY = "HANDS_TOUCH_MEET"  # frametop.conf: 0 = the fingers as tracked, on by default (handcontrollers.cpp)
GUIDE = os.path.join(os.environ.get("XDG_RUNTIME_DIR") or f"/run/user/{os.getuid()}", "frametop-hands", "pose-guide")
GUIDE_TOUCH_MS = 60 * 1000   # under poseguide.h's kStale
GUIDE_STALE_S = 15 * 60      # poseguide.h's kStale, handcontrollers.cpp's kGuideStale
# The held pose's trim (heldpose.h): frametop.conf key, the page's label, what + is, its unit, and how far
# either way it goes.
POSE = (
    ("HANDS_GAME_TILT", "Tilt", "up", "°", 180),
    ("HANDS_GAME_TURN", "Turn", "inward", "°", 180),
    ("HANDS_GAME_ROLL", "Roll", "top outward", "°", 180),
    ("HANDS_GAME_FORWARD", "Forward", "forward", "mm", 200),
    ("HANDS_GAME_INWARD", "Sideways", "inward", "mm", 200),
    ("HANDS_GAME_UP", "Up", "up", "mm", 200),
)
RANGE = {key: far for key, _, _, _, far in POSE}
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
# The Mapped chords rows: frametop.conf key, label, and what each choice says.
MAPPED = (
    (ft_hand_chords.MAPPED, "Mapped chords", {"both": "Run the action and press the button",
                                              "frametop": "Run the action only"}),
    (ft_hand_chords.MAPPED_GAMES, "Mapped chords in VR games", {"game": "Leave them to the game",
                                                                "both": "Run the action and press the game's button",
                                                                "frametop": "Run the action only"}),
)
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


def touch_meet(conf):
    """Whether touches are made to meet, as the driver reads HANDS_TOUCH_MEET: any number but 0,
    and on for none or one that isn't a number."""
    try:
        return float(conf.get(TOUCH_KEY, "").strip() or 1) != 0
    except ValueError:
        return True


class HandButtons(QObject):
    """The page's state. read_conf() reads frametop.conf, write_conf(key, value) sets one of its
    keys, reload() tells the relay to read it again, say(text, problem) speaks in the window."""
    changed = Signal()

    def __init__(self, read_conf, write_conf, reload, say, path=None, guide_path=None, parent=None):
        super().__init__(parent)
        self._read_conf, self._write_conf, self._reload, self._say = read_conf, write_conf, reload, say
        self._path = path
        self._guide_path = guide_path or GUIDE
        self._guide_timer = QTimer(self, interval=GUIDE_TOUCH_MS, timeout=self._touch_guide)
        if self.guide:
            self._guide_timer.start()   # left up by an earlier Settings: keep it until switched off
        app = QCoreApplication.instance()
        if app is not None:
            app.aboutToQuit.connect(lambda: self.setGuide(False))

    @Property(bool, notify=changed)
    def on(self):
        return self._read_conf().get(CONF_KEY, "1") != "0"

    @Slot(bool)
    def setOn(self, on):
        self._write_conf(CONF_KEY, "1" if on else "0")
        self._reload()
        self.changed.emit()
        self._say(f"Hand controllers in games: {'on' if on else 'off'}", False)

    @Property(bool, notify=changed)
    def touchMeet(self):
        return touch_meet(self._read_conf())

    @Slot(bool)
    def setTouchMeet(self, on):
        self._write_conf(TOUCH_KEY, "1" if on else "0")
        self.changed.emit()
        self._say("Touches meet on an avatar's hand" if on else "Fingers in games: as tracked", False)

    @Property("QVariantList", notify=changed)
    def mapped(self):
        """The Mapped chords rows: {key, label, choices: [{value, label}], index (in choices)}."""
        conf = self._read_conf()
        return [{"key": key, "label": label, "choices": [{"value": v, "label": choices[v]} for v in ft_hand_chords.CHOICES[key]],
                 "index": ft_hand_chords.CHOICES[key].index(ft_hand_chords.choice(conf, key))} for key, label, choices in MAPPED]

    @Slot(str, str)
    def setMapped(self, key, value):
        if value not in ft_hand_chords.CHOICES.get(key, ()):
            return
        self._write_conf(key, value)
        self._reload()
        self.changed.emit()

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

    @Property("QVariantList", notify=changed)
    def pose(self):
        """The held pose's trim: one {key, label, plus, unit, range, value} per axis, value whole
        (degrees or millimetres, as unit says) within ±range."""
        conf = self._read_conf()
        out = []
        for key, label, plus, unit, far in POSE:
            try:
                value = round(float(conf.get(key) or 0))
            except ValueError:
                value = 0
            out.append({"key": key, "label": label, "plus": plus, "unit": unit, "range": far,
                        "value": max(-far, min(far, value))})
        return out

    @Slot(str, int)
    def setPose(self, key, value):
        far = RANGE.get(key)
        if far is None:
            return
        # (no changed: the page already shows it, and a new pose list would rebuild its rows mid-drag,
        # taking the keyboard focus from the slider)
        self._write_conf(key, str(max(-far, min(far, int(value)))))

    @Slot()
    def resetPose(self):
        for key in RANGE:
            self._write_conf(key, "0")
        self.changed.emit()
        self._say("Hand pose in games: as tracked", False)

    @Property(bool, notify=changed)
    def guide(self):
        """Up while its flag is fresh, as the driver and the helper read it (poseguide.h's kStale): one left by
        a Settings that died long ago is down."""
        try:
            return time.time() - os.path.getmtime(self._guide_path) < GUIDE_STALE_S
        except OSError:
            return False

    @Slot(bool)
    def setGuide(self, on):
        try:
            if on:
                os.makedirs(os.path.dirname(self._guide_path), exist_ok=True)
                self._touch_guide()
                self._guide_timer.start()
            else:
                self._guide_timer.stop()
                if os.path.exists(self._guide_path):
                    os.remove(self._guide_path)
        except OSError as e:
            self._say(f"Couldn't {'show' if on else 'hide'} the pose guide: {e.strerror}", True)
        self.changed.emit()

    def _touch_guide(self):
        with open(self._guide_path, "a"):
            os.utime(self._guide_path)

    @Slot()
    def refresh(self):
        self.changed.emit()
