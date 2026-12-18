"""Frametop Settings' Speed per device (DeviceTuning.qml, on the Pointer page): each pointer device's
own speed, a multiple of the page's Pointer speed, and a Steam Controller's pad tuning (touch dead
zone, lift guard, smoothing), from conf/ft_device_tuning.py.

A row for each device that steers the 3D pointer: a connected mouse (3D pointer, or keyboard and 3D
pointer), and one away with a value saved. A Bluetooth Steam Controller's speed is its pads' and
sticks' on top of its Desktop Layout's sensitivity, and only its row has the pad sliders: a mouse
says nothing of a finger touching or lifting.

DeviceTuning is the page's object ("backend.deviceTuning"). It reads the devices and the rules, and
writes the rules, through what ft_input_settings' Backend hands it (its devices list and its rules
edit, which tells the relay), so it runs without a relay in input-settings/test/test_device_tuning.py.
"""
import ft_device_tuning as tuning  # (conf/, on the path from ft_input_settings.py)
from PySide6.QtCore import Property, QCoreApplication, QObject, QTimer, Signal, Slot

POINTER_ROLES = ("pointer", "combo")


def rows(devices, rules, pending=None):
    """[{id, name, connected, pads, keys, values: {key: value}}] for the page: the connected devices
    (Backend.devices' list) that steer the pointer, then those away with a value saved. pads: a
    Steam Controller (or one away with pad values saved). pending: {(id, key): value} not saved yet."""
    table = tuning.tunings(rules)
    for (device_id, key), value in (pending or {}).items():
        table.setdefault(device_id.lower(), {})[key] = value
    out = []
    for d in devices:
        own = table.get(d["id"].lower(), {})
        steers = d.get("role") in POINTER_ROLES and "mouse" in d.get("kinds", [])
        if d.get("connected") and steers or not d.get("connected") and own:
            fields = (tuning.SPEED,) + (tuning.PAD_FIELDS if d.get("pads") or set(own) - {"speed"} else ())
            out.append({"id": d["id"], "name": d.get("name") or d["id"], "connected": bool(d.get("connected")),
                        "pads": len(fields) > 1, "keys": [f.key for f in fields],  # (values' keys lose their order in QML)
                        "values": {f.key: tuning.of(table, d["id"], f) for f in fields}})
    return out


class DeviceTuning(QObject):
    """A slider's moves are saved once it rests for SAVE_MS: each save makes the relay read its
    rules again."""
    SAVE_MS = 300
    changed = Signal()

    def __init__(self, devices, read_rules, edit_rules, parent=None):
        """devices(): Backend.devices' list; read_rules(): the rules; edit_rules(change): Backend's
        _edit_rules (it saves, says what failed, and tells the relay)."""
        super().__init__(parent)
        self._devices, self._read, self._edit = devices, read_rules, edit_rules
        self._pending = {}  # {(id, key): (name, value)}
        self._timer = QTimer(self, singleShot=True, interval=self.SAVE_MS, timeout=self.save)
        if app := QCoreApplication.instance():
            app.aboutToQuit.connect(self.save)  # a move just before the window closes

    @Property("QVariantList", notify=changed)
    def rows(self):
        return rows(self._devices(), self._read(), {k: v for k, (_, v) in self._pending.items()})

    @Property("QVariantMap", constant=True)
    def fields(self):
        """{key: {label, min, max, step, default, unit}} for the sliders."""
        return {f.key: {"label": f.label, "min": f.low, "max": f.high, "step": f.step, "default": f.default,
                        "unit": f.unit} for f in tuning.FIELDS.values()}

    @Slot(str, str, str, float)
    def setValue(self, device_id, name, key, value):
        self._pending[(device_id, key)] = (name, value)
        self._timer.start()

    @Slot()
    def save(self):
        """The moves so far, in one edit of the rules."""
        self._timer.stop()
        pending, self._pending = self._pending, {}
        if pending:
            def change(rules):
                for (device_id, key), (name, value) in pending.items():
                    tuning.put(rules, device_id, name, key, value)
            self._edit(change)
        self.changed.emit()
