"""ft_laser_floor: the laser's height limit in frametop.conf, for the input relay's laser_floor_toggle and
Frametop Settings' Hands page (input-settings/laser_floor.py). ft-pointer applies it
(pointer/helper/laserfloor.h): with it on, a hand lower than it has no laser.

  POINTER_LASER_FLOOR=1       on (0, the default: off)
  POINTER_LASER_FLOOR_CM=50   how far under your eyes it is

With no POINTER_LASER_FLOOR, an older frametop.conf's POINTER_RAY_RAISED above 0 (the hand ray's own
limit until 2026-12-20) is the limit, on: the helper reads it the same way.
Standard library only: the relay runs it with the host's python3.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ft_conf  # noqa: E402

ON_KEY, CM_KEY, OLD_KEY = "POINTER_LASER_FLOOR", "POINTER_LASER_FLOOR_CM", "POINTER_RAY_RAISED"
# ft-pointer's loadConfig has the same (pointer/tests/test_laser_floor.py checks it).
CM_DEFAULT, CM_MIN, CM_MAX = 50, 10, 80


def _clamp(cm):
    return min(max(cm, CM_MIN), CM_MAX)


def _old(conf):
    """An older conf's limit, or None: what counts until POINTER_LASER_FLOOR is set."""
    old = ft_conf.number(conf, OLD_KEY, 0)
    return _clamp(old) if ON_KEY not in conf and old > 0 else None


def read(conf):
    """(on, cm) as the pointer helper uses them."""
    old = _old(conf)
    if old is not None:
        return True, old
    return ft_conf.number(conf, ON_KEY, 0) != 0, _clamp(ft_conf.number(conf, CM_KEY, CM_DEFAULT))


def writes(conf, on=None, cm=None):
    """{key: value} that switches it `on` (or off) or puts it at `cm`, in a frametop.conf that's `conf` now. Only
    what's asked, so the switch turned elsewhere meanwhile stays as it is; both keys when an old
    POINTER_RAY_RAISED was the limit, which no longer counts then."""
    if _old(conf) is not None:
        was_on, was_cm = read(conf)
        on, cm = was_on if on is None else on, was_cm if cm is None else cm
    out = {}
    if cm is not None:
        out[CM_KEY] = format(_clamp(cm), "g")
    if on is not None:
        out[ON_KEY] = "1" if on else "0"
    return out


def toggle(path=None):
    """The limit off if it's on, else on, in frametop.conf: (on, cm) now. OSError when it can't be written."""
    conf = ft_conf.read(path or ft_conf.PATH)
    on, cm = read(conf)
    for key, value in writes(conf, on=not on).items():
        ft_conf.set_value(key, value, path or ft_conf.PATH)
    return not on, cm


def notice(on, cm):
    """The pill's words ("TITLE|DETAIL", ft-screens' "notice") after a toggle."""
    return (f"Laser height limit on|No laser from a hand more than {cm:g} cm under your eyes" if on
            else "Laser height limit off|A low hand has its laser too")
