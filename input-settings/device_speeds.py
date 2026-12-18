"""Frametop Settings' Speed per device (DeviceSpeeds.qml, on the Pointer page): each pointer device's
own speed, a multiple of the page's Pointer speed (conf/ft_device_speed.py).

A row for each device that steers the 3D pointer: a connected mouse (3D pointer, or keyboard and 3D
pointer), and one away with a speed saved. A Bluetooth Steam Controller's is the speed of its pads
and sticks on top of its Desktop Layout's sensitivity.

DeviceSpeeds is the page's object ("backend.deviceSpeeds"). It reads the devices and the rules, and
writes the rules, through what ft_input_settings' Backend hands it (its devices list and its rules
edit, which tells the relay), so it runs without a relay in input-settings/test/test_device_speeds.py.
"""
import ft_device_speed  # (conf/, on the path from ft_input_settings.py)
from PySide6.QtCore import Property, QCoreApplication, QObject, QTimer, Signal, Slot

POINTER_ROLES = ("pointer", "combo")


def rows(devices, rules, pending=None):
    """[{id, name, speed, connected}] for the page: the connected devices (Backend.devices' list)
    that steer the pointer, then those away with a speed saved. pending: {id: speed} not saved yet."""
    table = {**ft_device_speed.speeds(rules), **{k.lower(): v for k, v in (pending or {}).items()}}
    out = []
    for d in devices:
        steers = d.get("role") in POINTER_ROLES and "mouse" in d.get("kinds", [])
        if d.get("connected") and steers or not d.get("connected") and d["id"].lower() in table:
            out.append({"id": d["id"], "name": d.get("name") or d["id"], "connected": bool(d.get("connected")),
                        "speed": ft_device_speed.of(table, d["id"])})
    return out


class DeviceSpeeds(QObject):
    """A slider's moves are saved once it rests for SAVE_MS: each save makes the relay read its
    rules again."""
    SAVE_MS = 300
    changed = Signal()

    def __init__(self, devices, read_rules, edit_rules, parent=None):
        """devices(): Backend.devices' list; read_rules(): the rules; edit_rules(change): Backend's
        _edit_rules (it saves, says what failed, and tells the relay)."""
        super().__init__(parent)
        self._devices, self._read, self._edit = devices, read_rules, edit_rules
        self._pending = {}  # {id: (name, speed)}
        self._timer = QTimer(self, singleShot=True, interval=self.SAVE_MS, timeout=self.save)
        if app := QCoreApplication.instance():
            app.aboutToQuit.connect(self.save)  # a move just before the window closes

    @Property("QVariantList", notify=changed)
    def rows(self):
        return rows(self._devices(), self._read(), {i: s for i, (_, s) in self._pending.items()})

    @Property("QVariantMap", constant=True)
    def range(self):
        return {"min": ft_device_speed.MIN, "max": ft_device_speed.MAX, "step": ft_device_speed.STEP,
                "default": ft_device_speed.DEFAULT}

    @Slot(str, str, float)
    def setSpeed(self, device_id, name, speed):
        self._pending[device_id] = (name, speed)
        self._timer.start()

    @Slot()
    def save(self):
        """The moves so far, in one edit of the rules."""
        self._timer.stop()
        pending, self._pending = self._pending, {}
        if pending:
            def change(rules):
                for device_id, (name, speed) in pending.items():
                    ft_device_speed.put(rules, device_id, name, speed)
            self._edit(change)
        self.changed.emit()
