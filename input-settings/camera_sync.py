"""Frametop Settings' camera row (CameraSync.qml, on the Hands page): whether the headset's upper
cameras are in step with the side ones, what knocked them out, and the button that brings them
back (hands/camsync.py; hands/ft-camwatch --resync on the host).

Out of step, hand tracking runs on the side cameras alone and loses a hand near the edge of the
view. The way back stops SteamVR's tracking for about 15 s, so it is a button for the wearer and
never done from here by itself; hands/ft-camwatch does it only while the headset is off.

CameraSync is the page's object ("backend.cameraSync"). It reads the XRService log off the UI
thread (the log is tens of megabytes by the afternoon) when the page asks, and runs the resync
on the host through what ft_input_settings' Backend hands it.
"""
import os
import sys
import threading
import time

from PySide6.QtCore import Property, QObject, Signal, Slot

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO, "hands"))
import camsync  # noqa: E402

CAMWATCH = os.path.join(REPO, "hands", "ft-camwatch")
# the new XRService (handsrate's wait), its cameras settling, ft-camd's ring, and slack under load
RESYNC_TIMEOUT = 2 * (30.0 + camsync.SETTLE_WAIT)
COOLDOWN = 15.0   # SteamVR gives up on an XRService that stops more than five times in a minute


def describe(status):
    """{"state", "text", "hint"} for the row, from camsync.status()."""
    state = status.get("state", "unknown")
    if state == "in":
        text = "Upper cameras in step with the side ones."
    elif state == "out":
        text = "Upper cameras out of step since %s: %s. Hands are tracked with the side cameras alone." % (
            camsync.clock(status.get("at", 0)), status.get("cause_text") or "SteamVR restarted its cameras")
    elif state == "settling":
        text = "The cameras are starting…"
    else:
        text = "Can't tell: %s." % (status.get("text") or "no XRService log")
    hint = ""
    if state == "out" and status.get("camera_control"):
        hint = ("Camera Control switches Room View between colour and black and white as the room's light "
                "changes, and each switch restarts the tracking cameras. Turning its automatic switch off "
                "stops that.")
    return {"state": state, "text": text, "hint": hint}


class CameraSync(QObject):
    changed = Signal()

    def __init__(self, host, say, status=camsync.status, parent=None):
        super().__init__(parent)
        self._host, self._say, self._status = host, say, status
        self._view = {"state": "unknown", "text": "…", "hint": ""}
        self._busy = self._reading = False

    @Property("QVariantMap", notify=changed)
    def view(self):
        return self._view

    @Property(bool, notify=changed)
    def busy(self):
        return self._busy

    @Slot()
    def refresh(self):
        """Read the log again, off the UI thread; one read at a time."""
        if self._reading:
            return
        self._reading = True

        def job():
            try:
                self._view = describe(self._status())
            except OSError as e:
                self._view = {"state": "unknown", "text": f"Can't tell: {e}.", "hint": ""}
            finally:
                self._reading = False
                self.changed.emit()
        threading.Thread(target=job, daemon=True).start()

    @Slot()
    def resync(self):
        """hands/ft-camwatch --resync --worn-ok on the host, off the UI thread: the wearer asked.
        One at a time, and not again until COOLDOWN after it."""
        if self._busy:
            return
        self._busy = True
        self.changed.emit()

        def job():
            try:
                r = self._host("python3", CAMWATCH, "--resync", "--worn-ok", timeout=RESYNC_TIMEOUT)
                lines = (r.stdout.strip() or r.stderr.strip() or "no answer").splitlines()
                said = lines[-1].split(" resync: ", 1)[-1][:400]
                self._say(said, r.returncode != 0)
                try:
                    self._view = describe(self._status())
                except OSError:
                    pass
                self.changed.emit()
                time.sleep(COOLDOWN)
            finally:   # whatever went wrong, the button isn't left held
                self._busy = False
                self.changed.emit()
        threading.Thread(target=job, daemon=True).start()
