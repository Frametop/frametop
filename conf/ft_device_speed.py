"""ft_device_speed: each pointer device's own speed, on top of the Pointer page's speed.

The Pointer page's speed (POINTER_SENSITIVITY in frametop.conf, degrees per mouse count) is every
device's. A device can have its own multiple of it, saved with its role in the input rules
(~/.config/frametop-input.json):

    "devices": {"<id>": {"speed": 1.5, "name": "...", "role": "..."}}

id is the relay's for the device (a Bluetooth address, else "usb:vendor:product:name"), so a
Bluetooth Steam Controller's is its address, whether the relay reads it as a mouse or as the
controller it is (input/steamctl.py). 1 is the page's speed, and isn't saved. Users: the input
relay (input/input-relay.py) and Frametop Settings' Pointer page (input-settings/device_speeds.py).
"""
import math

MIN, MAX, STEP, DEFAULT = 0.1, 5.0, 0.05, 1.0


def clamp(value):
    """A speed within MIN..MAX, on a STEP, or None for one that isn't a number."""
    if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value):
        return None
    return round(round(min(MAX, max(MIN, value)) / STEP) * STEP, 2)


def speeds(rules):
    """{id: speed} for each device with a speed of its own (not DEFAULT) in the rules."""
    out = {}
    devices = rules.get("devices") if isinstance(rules, dict) else None
    for device_id, rule in (devices.items() if isinstance(devices, dict) else ()):
        speed = clamp(rule.get("speed")) if isinstance(rule, dict) else None
        if speed is not None and not math.isclose(speed, DEFAULT):
            out[str(device_id).lower()] = speed
    return out


def of(table, device_id):
    """A device's speed from speeds()' table: DEFAULT for one without its own."""
    return table.get((device_id or "").lower(), DEFAULT)


def put(rules, device_id, name, speed):
    """Save a device's speed in the rules (DEFAULT, or None, takes its own away). Its name goes with
    it, so the Pointer page can list it while it's away."""
    devices = rules.setdefault("devices", {})
    rule = devices.get(device_id)
    rule = dict(rule) if isinstance(rule, dict) else {}
    speed = clamp(speed) if speed is not None else None
    if speed is None or math.isclose(speed, DEFAULT):
        rule.pop("speed", None)
    else:
        rule["speed"] = round(speed, 2)
        if name and "name" not in rule:
            rule["name"] = name
    if set(rule) <= {"name"} and not (rules.get("buttons") or {}).get(device_id):
        devices.pop(device_id, None)  # its name was kept only for its speed
    else:
        devices[device_id] = rule
