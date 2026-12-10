"""The Hands page's pinch scroll: which way it goes as the hand moves up or down, and how fast.

A three-finger pinch (the thumb on the index and middle tips) scrolls in gaze mode and on the hand ray,
and a held middle pinch on the ray does too: the pointer helper multiplies each by a setting,
POINTER_GAZE_SCROLL and POINTER_RAY_SCROLL (1 by default, -1 turns it round, 0 turns it off), and the
SteamVR driver a hand controller's scroll by the second (pointer/driver/hands/chords.h). The switch
flips both signs together, the slider sets both sizes, and neither touches the other's part. One
that's off stays off.
Standard library only; the conf is frametop.conf as a {key: value} dict (ft_conf)."""

KEYS = ("POINTER_RAY_SCROLL", "POINTER_GAZE_SCROLL")
# The speed slider, in percent. SteamVR scrolls a laser at most 20 steps a second, which 100% reaches 4 cm
# from the pinch: more reaches it nearer, less stays under it.
SPEED_MIN, SPEED_MAX, SPEED_STEP, SPEED_DEFAULT = 10, 300, 10, 100


def _value(conf, key):
    try:
        return float(conf.get(key, "").strip() or 1)
    except ValueError:
        return 1.0   # (as the helper reads one it can't parse: its default)


def inverted(conf):
    """The switch's state: the first of KEYS that scrolls at all scrolls the other way round."""
    for key in KEYS:
        v = _value(conf, key)
        if v:
            return v < 0
    return False


def writes(conf, on):
    """{key: value} to write for the switch on or off: each setting's speed with its sign set."""
    out = {}
    for key in KEYS:
        v = _value(conf, key)
        if v and (v < 0) != on:
            out[key] = format(-v, "g")
    return out


def speed(conf):
    """The slider's percent: the first of KEYS that scrolls at all, or 0 with both off."""
    for key in KEYS:
        v = _value(conf, key)
        if v:
            return min(max(round(abs(v) * 100), SPEED_MIN), SPEED_MAX)
    return 0


def speed_writes(conf, percent):
    """{key: value} to write for the slider at percent: each setting's sign with that speed."""
    size = min(max(percent, SPEED_MIN), SPEED_MAX) / 100
    out = {}
    for key in KEYS:
        v = _value(conf, key)
        if v and abs(v) != size:
            out[key] = format(size if v > 0 else -size, "g")
    return out
