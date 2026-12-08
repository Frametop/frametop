"""The Hands page's Invert pinch scroll switch: which way a pinch scrolls as the hand moves up or down.

A three-finger pinch (the thumb on the index and middle tips) scrolls in gaze mode and on the hand ray,
and a held middle pinch on the ray does too: the pointer helper multiplies each by a setting,
POINTER_GAZE_SCROLL and POINTER_RAY_SCROLL (1 by default, -1 turns it round, 0 turns it off). The
switch flips both signs together and keeps a speed someone set by hand. One that's off stays off.
Standard library only; the conf is frametop.conf as a {key: value} dict (ft_conf)."""

KEYS = ("POINTER_RAY_SCROLL", "POINTER_GAZE_SCROLL")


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
