"""Frametop Settings' Finger taps (FingerTaps.qml, on the Hands page): for each finger, how close its tip
comes to the thumb's before a tap registers (press), and how far it opens before the tap lets go
(release).

frametop.conf's HANDS_TAP_<FINGER>_PRESS and _RELEASE, in metres (conf/fttaps.h has the same keys and
limits). The SteamVR hand controllers' chords read every finger's (pointer/driver/hands/chords.h), and
ft-hands' index and middle pinches theirs (hands/track/tapwatch.h), each within a second, so nothing
restarts. A finger with no setting keeps each detector's own default: the hand controllers' 22 and
40 mm, which the page shows; ft-hands' pinches press at 20 mm and let go at HANDS_PINCH_END (45 mm).

TapDistances is the page's object ("backend.fingerTaps"). It reads and writes frametop.conf only
through what ft_input_settings' Backend hands it, so input-settings/test/test_tap_distances.py runs it
without a window.
"""
from PySide6.QtCore import Property, QObject, Signal, Slot

FINGERS = (("INDEX", "Index"), ("MIDDLE", "Middle"), ("RING", "Ring"), ("LITTLE", "Pinky"))
# Millimetres, as conf/fttaps.h's kPressMin, kPressMax, kReleaseMax and kGap.
PRESS_MIN, PRESS_MAX, RELEASE_MAX, GAP = 8, 40, 80, 4
DEFAULT_PRESS, DEFAULT_RELEASE = 22, 40   # the hand controllers' (chords.h ChordParams)


def key(finger, release):
    return f"HANDS_TAP_{finger}_{'RELEASE' if release else 'PRESS'}"


def clamp(press, release):
    """(press, release) in mm within the limits, the release at least GAP past the press."""
    press = min(max(press, PRESS_MIN), PRESS_MAX)
    return press, min(max(release, press + GAP), RELEASE_MAX)


def _mm(conf, k, default):
    try:
        text = conf.get(k, "").strip()
        return float(text) * 1000 if text else default
    except ValueError:
        return default   # (as the readers take one they can't parse: the default)


def distances(conf, finger):
    """finger's (press, release) in whole mm, as the hand controllers use them."""
    press, release = clamp(_mm(conf, key(finger, False), DEFAULT_PRESS), _mm(conf, key(finger, True), DEFAULT_RELEASE))
    return round(press), round(release)


def writes(conf, finger, which, mm):
    """{key: value} to write for finger's press or release ("press" or "release") moved to mm. Both of
    the finger's keys, so every detector then goes by what the page shows; the other one moves too when
    the gap between them would close (a press pushes its release out, a release pulls its press in)."""
    press, release = distances(conf, finger)
    if which == "press":
        press = min(max(mm, PRESS_MIN), PRESS_MAX)
        release = max(release, press + GAP)
    else:
        release = min(max(mm, PRESS_MIN + GAP), RELEASE_MAX)
        press = min(press, release - GAP)
    press, release = clamp(press, release)
    return {key(finger, False): format(press / 1000, "g"), key(finger, True): format(release / 1000, "g")}


class TapDistances(QObject):
    """The page's state. read_conf() reads frametop.conf, write_conf(key, value) sets one of its keys,
    say(text, problem) speaks in the window."""
    changed = Signal()

    def __init__(self, read_conf, write_conf, say, parent=None):
        super().__init__(parent)
        self._read_conf, self._write_conf, self._say = read_conf, write_conf, say

    @Property("QVariantMap", constant=True)
    def limits(self):
        """The sliders' ends and defaults, mm."""
        return {"pressMin": PRESS_MIN, "pressMax": PRESS_MAX, "releaseMin": PRESS_MIN + GAP, "releaseMax": RELEASE_MAX,
                "press": DEFAULT_PRESS, "release": DEFAULT_RELEASE}

    @Property("QVariantList", notify=changed)
    def fingers(self):
        """One {finger, label, press, release} per finger, in mm."""
        conf = self._read_conf()
        out = []
        for finger, label in FINGERS:
            press, release = distances(conf, finger)
            out.append({"finger": finger, "label": label, "press": press, "release": release})
        return out

    @Slot(str, str, int)
    def setTap(self, finger, which, mm):
        if finger not in dict(FINGERS) or which not in ("press", "release"):
            return
        conf = self._read_conf()
        before = distances(conf, finger)
        out = writes(conf, finger, which, mm)
        for k, v in out.items():
            self._write_conf(k, v)
        after = distances(out, finger)
        # (only when the other slider moved with it: a new list rebuilds the rows mid-drag)
        if (after[1] != before[1]) if which == "press" else (after[0] != before[0]):
            self.changed.emit()

    @Slot()
    def reset(self):
        for finger, _ in FINGERS:
            self._write_conf(key(finger, False), format(DEFAULT_PRESS / 1000, "g"))
            self._write_conf(key(finger, True), format(DEFAULT_RELEASE / 1000, "g"))
        self.changed.emit()
        self._say(f"Finger taps: press at {DEFAULT_PRESS} mm, let go at {DEFAULT_RELEASE} mm", False)
