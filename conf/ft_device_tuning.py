"""ft_device_tuning: each pointer device's own tuning, on Frametop Settings' Pointer page.

The Pointer page's speed (POINTER_SENSITIVITY in frametop.conf, degrees per mouse count) is every
device's. A device can have its own multiple of it, and a Steam Controller its pads' touch dead
zone, lift guard and smoothing, saved with its role in the input rules
(~/.config/frametop-input.json):

    "devices": {"<id>": {"speed": 1.5, "touch_zone": 3, "lift_ms": 60, "smooth_ms": 15, "name": ...}}

id is the relay's for the device (a Bluetooth address, else "usb:vendor:product:name"), so a
Bluetooth Steam Controller's is its address, whether the relay reads it as a mouse or as the
controller it is (input/steamctl.py). A value at its default isn't saved. A mouse says only how far
it moved, not when a finger touches or lifts, so the pad fields are a Steam Controller's alone
(input/steamctl_pads.py PadPointer). Users: the input relay (input/input-relay.py) and the Pointer
page (input-settings/device_tuning.py).
"""
import math
from collections import namedtuple

Field = namedtuple("Field", "key label low high step default unit")
SPEED = Field("speed", "Speed", 0.1, 5.0, 0.05, 1.0, "×")
# How far a thumb goes after touching down before the pointer moves, in percent of the pad's width
# (input/steamctl_pads.py LAND was 1500 of its 65536 units).
TOUCH = Field("touch_zone", "Touch dead zone", 0.0, 10.0, 0.5, 2.5, "%")
# How long a pad's motion is held back, and dropped if the thumb lifts first.
LIFT = Field("lift_ms", "Lift guard", 0, 150, 5, 45, "ms")
# How long a pad's motion is averaged over.
SMOOTH = Field("smooth_ms", "Smoothing", 0, 100, 5, 0, "ms")
FIELDS = {f.key: f for f in (SPEED, TOUCH, LIFT, SMOOTH)}
PAD_FIELDS = (TOUCH, LIFT, SMOOTH)
PAD_WIDTH = 65536  # a Steam Controller pad's units across


def clamp(field, value):
    """A value within the field's range, on a step, or None for one that isn't a number."""
    if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value):
        return None
    return round(round(min(field.high, max(field.low, value)) / field.step) * field.step, 2)


def tunings(rules):
    """{id: {key: value}} for each device with a value of its own (not its default) in the rules."""
    out = {}
    devices = rules.get("devices") if isinstance(rules, dict) else None
    for device_id, rule in (devices.items() if isinstance(devices, dict) else ()):
        if not isinstance(rule, dict):
            continue
        own = {}
        for key, field in FIELDS.items():
            value = clamp(field, rule.get(key))
            if value is not None and not math.isclose(value, field.default):
                own[key] = value
        if own:
            out[str(device_id).lower()] = own
    return out


def of(table, device_id, field=SPEED):
    """A device's value from tunings()' table: the field's default for one without its own."""
    return table.get((device_id or "").lower(), {}).get(field.key, field.default)


def put(rules, device_id, name, key, value):
    """Save one of a device's values in the rules (its default, or None, takes its own away). Its
    name goes with it, so the Pointer page can list it while it's away."""
    field = FIELDS[key]
    devices = rules.setdefault("devices", {})
    rule = devices.get(device_id)
    rule = dict(rule) if isinstance(rule, dict) else {}
    value = clamp(field, value) if value is not None else None
    if value is None or math.isclose(value, field.default):
        rule.pop(key, None)
    else:
        rule[key] = value
        if name and "name" not in rule:
            rule["name"] = name
    if set(rule) <= {"name"} and not (rules.get("buttons") or {}).get(device_id):
        devices.pop(device_id, None)  # its name was kept only for its tuning
    else:
        devices[device_id] = rule


def pad(own, report_s):
    """A controller's pad tuning for input/steamctl_pads.py PadPointer, from its tunings() entry:
    {"land": units, "guard": reports, "smooth": reports}."""
    def get(field):
        return own.get(field.key, field.default)
    return {"land": get(TOUCH) / 100 * PAD_WIDTH, "guard": round(get(LIFT) / 1000 / report_s),
            "smooth": get(SMOOTH) / 1000 / report_s}
