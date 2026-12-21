"""Frametop Settings' Laser height limit (LaserFloor.qml, on the Hands page): a switch, and how far under
your eyes a hand loses its laser.

frametop.conf's POINTER_LASER_FLOOR and POINTER_LASER_FLOOR_CM (conf/ft_laser_floor.py), which
ft-pointer reads again on "reload". The input relay's laser_floor_toggle (a palm tile, a button or a key
combination) turns the same switch, so the window's poll asks LaserFloor to look again (refresh()).

LaserFloor is the page's object ("backend.laserFloor"). It reads and writes frametop.conf only through
what ft_input_settings' Backend hands it, so input-settings/test/test_laser_floor.py runs it without a window.
"""
import ft_laser_floor as floor
from PySide6.QtCore import Property, QObject, Signal, Slot


class LaserFloor(QObject):
    """The page's state. read_conf() reads frametop.conf, write_conf(key, value) sets one of its keys,
    reload() has ft-pointer read it again."""
    changed = Signal()

    def __init__(self, read_conf, write_conf, reload, parent=None):
        super().__init__(parent)
        self._read_conf, self._write_conf, self._reload = read_conf, write_conf, reload
        self._now = floor.read(read_conf())

    @Property("QVariantMap", constant=True)
    def limits(self):
        """The slider's ends and default, cm."""
        return {"min": floor.CM_MIN, "max": floor.CM_MAX, "cm": floor.CM_DEFAULT}

    @Property(bool, notify=changed)
    def on(self):
        return self._now[0]

    @Property(int, notify=changed)
    def cm(self):
        return round(self._now[1])

    @Slot()
    def refresh(self):
        now = floor.read(self._read_conf())
        if now != self._now:
            self._now = now
            self.changed.emit()

    @Slot(bool)
    def setOn(self, on):
        self._write(on=on)

    @Slot(int)
    def setCm(self, cm):
        self._write(cm=cm)

    def _write(self, **what):
        # (frametop.conf as it is now, not as the last poll saw it: the switch may have been turned elsewhere since)
        for key, value in floor.writes(self._read_conf(), **what).items():
            self._write_conf(key, value)
        self._reload()
        self.refresh()
