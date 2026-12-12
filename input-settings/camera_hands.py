"""Frametop Settings' real-hand passthrough (CameraHands.qml, on the Hands page): your own hands
as the headset's cameras see them, drawn by ft-handview in place of a hand model
(HANDS_VIEW_MODEL=camera; hands/rendered-hands.md, "Your real hands").

It took the place of the hand cut-outs' card (holes in Frametop's panels for Room View to show
through: HANDS_CUTOUTS, hands/cutouts.md). The switch picks the camera hands or goes back to the
model drawn before (HANDS_VIEW_MODEL_DRAWN keeps its name), and either way turns cut-outs that
are still on off: the two would both draw the hand. The tight profile follows the outline.
With it off, a separate margin protects the fingers. Each slider changes a
setting ft-handview reads as it starts and a `camera` command it takes at once:

  HANDS_VIEW_CAMERA_TIGHT   follow the camera outline unless set to 0
  HANDS_VIEW_CAMERA_MARGIN  mm of extra coverage with the tight profile off
  HANDS_VIEW_CAMERA_GROW    mm past the tracked hand the picture reaches
  HANDS_VIEW_CAMERA_SOFT    ... the last this many mm of it fading out
  HANDS_VIEW_CAMERA_BRIGHT  how bright the hand is lifted to (0.05 to 1)

The colour switch, HANDS_VIEW_COLOR (on unless "0"), lets the hands come in colour when the
Arcturus camera module puts Room View in colour (black and white without the module); off keeps
them black and white, which uses the tracking cameras. ft-handview takes it at once as `camera colour on|off`.

The module's own app can hold the colour cameras instead of SteamVR: Arcturus's Camera Control
takes them for its colour Room View. Then no hands can be in colour, so the page says that
(colour_note).

Plain functions for the settings, and CameraHands, the page's object ("backend.cameraHands"),
which reads and writes frametop.conf and talks to ft-handview and ft-screens only through what
ft_input_settings' Backend hands it, so it runs without either in
input-settings/test/test_camera_hands.py.
"""
import os
import sys

from PySide6.QtCore import Property, QObject, QProcess, Signal, Slot

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "hands"))
import camcheck  # noqa: E402
import camsync  # noqa: E402

MODEL = "camera"
MODEL_KEY = "HANDS_VIEW_MODEL"
DRAWN_KEY = "HANDS_VIEW_MODEL_DRAWN"
DEFAULT_MODEL = "ultraleap"   # avatar/hand_models.py's DEFAULT (the test checks they agree)
CUTOUTS_KEY = "HANDS_CUTOUTS"
COLOUR_KEY = "HANDS_VIEW_COLOR"
# name: (frametop.conf key, least, most, step, default); grow and soft in mm, as screens/handcamera.h's
# Params start (its Command takes more: these are the ends that still look like a hand)
LOOK = {
    "margin": ("HANDS_VIEW_CAMERA_MARGIN", 0.0, 5.0, 0.5, 1.5),
    "grow": ("HANDS_VIEW_CAMERA_GROW", 0.0, 12.0, 0.5, 5.0),
    "soft": ("HANDS_VIEW_CAMERA_SOFT", 0.0, 10.0, 0.5, 6.0),
    "bright": ("HANDS_VIEW_CAMERA_BRIGHT", 0.3, 1.0, 0.02, 0.44),
}


def is_on(conf):
    """Your real hands are what's drawn: the default, as ft-handview reads an unset model."""
    return (conf.get(MODEL_KEY, "") or MODEL) == MODEL


def clamp(what, value):
    _key, lo, hi, _step, _default = LOOK[what]
    return round(min(max(float(value), lo), hi), 2)


def look(conf):
    """{name: value} for the sliders: the settings, kept in range; the default for one that isn't a number."""
    out = {}
    for what, (key, _lo, _hi, _step, default) in LOOK.items():
        try:
            out[what] = clamp(what, conf.get(key, "").strip() or default)
        except ValueError:
            out[what] = default
    return out


def switch(conf, on, default=DEFAULT_MODEL):
    """({key: value} to write, the model ft-handview is told) for the switch going ON or off.
    On remembers the model drawn until now; off goes back to it. Cut-outs still on go off."""
    now = conf.get(MODEL_KEY, "") or MODEL
    writes = {}
    if on:
        if now != MODEL:
            writes[DRAWN_KEY] = now
        model = MODEL
    elif now != MODEL:
        model = now   # off already: the model drawn stays
    else:
        model = conf.get(DRAWN_KEY, "") or default
        if model == MODEL:
            model = default
    if now != model:
        writes[MODEL_KEY] = model
    if conf.get(CUTOUTS_KEY, "0") == "1":
        writes[CUTOUTS_KEY] = "0"
    return writes, model


def colour_wanted(conf):
    return conf.get(COLOUR_KEY, "").strip() != "0"


def colour_note(conf, ring, camera_control):
    """Why the hands are black and white though colour is on: Camera Control runs and ft-camd (its
    ring, camcheck.read_ring's) has the tracking cameras but no colour ones. Else ""."""
    if not (is_on(conf) and colour_wanted(conf) and camera_control):
        return ""
    if not ring or not ring["alive"] or ring["colour"]:
        return ""
    return ("Black and white for now: SteamVR doesn't have the colour cameras. Arcturus Camera Control takes them for "
            "its own colour Room View. Turn off its automatic switch and its colour passthrough; if your hands stay "
            "black and white, restart SteamVR.")


class CameraHands(QObject):
    changed = Signal()

    def __init__(self, read_conf, write_conf, send_view, send_screens, parent=None,
                 read_ring=lambda: camcheck.read_ring(camcheck.default_ring()),
                 camera_control=camsync.camera_control_runs):
        super().__init__(parent)
        self._read, self._write = read_conf, write_conf
        self._view, self._screens = send_view, send_screens
        self._ring, self._camera_control = read_ring, camera_control
        self._note = ""
        self._sample = QProcess(self)
        self._sample.finished.connect(self._sampleFinished)
        self._sample.errorOccurred.connect(self._sampleError)
        self._sample_note = ""

    @Property(str, notify=changed)
    def sampleNote(self):
        return self._sample_note

    @Property(bool, notify=changed)
    def recording(self):
        return self._sample.state() != QProcess.NotRunning

    @Slot()
    def recordFit(self):
        if self.recording or not self.on:
            return
        root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
        self._sample_note = "Recording for 8 seconds. Spread your fingers, turn both hands and bend your wrists."
        self._sample.start(os.path.join(root, "screens", "build", "ft-handview"), ["--record-fit"])
        self.changed.emit()

    @Slot()
    def stopRecording(self):
        if self.recording:
            self._sample.terminate()

    def _sampleError(self, error):
        if error == QProcess.FailedToStart:
            self._sample_note = "Could not start the hand recorder."
            self.changed.emit()

    def _sampleFinished(self, code, status):
        lines = bytes(self._sample.readAllStandardOutput()).decode(errors="replace").splitlines()
        if code == 0 and status == QProcess.NormalExit and lines and os.path.isabs(lines[-1]):
            self._sample_note = "Saved on this headset in " + lines[-1]
        else:
            self._sample_note = "No complete sample. Check hand tracking and hold your hands in view."
        self.changed.emit()

    @Property(bool, notify=changed)
    def on(self):
        return is_on(self._read())

    @Property(bool, notify=changed)
    def cutoutsOn(self):
        """The older passthrough (holes in the panels) is still on: the switch turns it off."""
        return self._read().get(CUTOUTS_KEY, "0") == "1"

    @Property(bool, notify=changed)
    def colour(self):
        """Colour hands while Room View is in colour (the default); off forces black and white."""
        return colour_wanted(self._read())

    @Property(str, notify=changed)
    def colourNote(self):
        return self._note

    @Slot()
    def refresh(self):
        """Look again at who has the colour cameras (the page, as it opens)."""
        note = colour_note(self._read(), self._ring(), self._camera_control())
        if note != self._note:
            self._note = note
            self.changed.emit()

    @Property(bool, notify=changed)
    def guide(self):
        return self._read().get("HANDS_VIEW_CAMERA_GUIDE", "1") != "0"

    @Slot(bool)
    def setGuide(self, on):
        self._write("HANDS_VIEW_CAMERA_GUIDE", "1" if on else "0")
        self._view(f"camera guide {'on' if on else 'off'}")
        self.changed.emit()

    @Slot()
    def fit(self):
        self._view("camera fit start")

    @Slot()
    def skipFit(self):
        self._view("camera fit skip")

    @Property(bool, notify=changed)
    def tight(self):
        return self._read().get("HANDS_VIEW_CAMERA_TIGHT", "1") != "0"

    @Slot(bool)
    def setTight(self, on):
        self._write("HANDS_VIEW_CAMERA_TIGHT", "1" if on else "0")
        self._view(f"camera tight {'on' if on else 'off'}")
        self.changed.emit()

    @Property(bool, notify=changed)
    def arm(self):
        return self._read().get("HANDS_VIEW_CAMERA_ARM", "1") != "0"

    @Slot(bool)
    def setArm(self, on):
        self._write("HANDS_VIEW_CAMERA_ARM", "1" if on else "0")
        self._view(f"camera arm {'on' if on else 'off'}")
        self.changed.emit()

    @Slot(bool)
    def setColour(self, on):
        self._write(COLOUR_KEY, "1" if on else "0")
        self._view(f"camera colour {'on' if on else 'off'}")
        self.changed.emit()
        self.refresh()

    @Property("QVariantMap", notify=changed)
    def look(self):
        return look(self._read())

    @Property("QVariantMap", constant=True)
    def ranges(self):
        return {what: {"min": lo, "max": hi, "step": step, "default": default}
                for what, (_key, lo, hi, step, default) in LOOK.items()}

    @Slot(bool)
    def setOn(self, on):
        writes, model = switch(self._read(), bool(on))
        for key, value in writes.items():
            self._write(key, value)
        if MODEL_KEY in writes:
            self._view(f"model {model}")
        if CUTOUTS_KEY in writes:
            self._screens("cutouts off")
        self.changed.emit()

    @Slot(str, float)
    def setLook(self, what, value):
        """One slider: written, and to ft-handview now."""
        if what not in LOOK:
            return
        text = format(clamp(what, value), "g")
        self._write(LOOK[what][0], text)
        self._view(f"camera {what} {text}")
        self.changed.emit()

    @Slot()
    def resetLook(self):
        for what, spec in LOOK.items():
            self.setLook(what, spec[4])
