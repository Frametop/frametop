"""Three quick presses of the headset's button (on its right side) close the gaze service's panel:
the way out of a calibration for someone with controllers only, whose presses (a click, Enter, a
pinch) the panel can't take (user, 2026-12-07: "implement the ability to close the calibration with
the triple aux").

TripleTap counts presses; Watcher reads the button (recorder/button.py's ButtonReader: shared,
never grabbed, so SteamVR and the input relay still see each press) on a thread while a panel is up,
and the gaze service's loop asks it fired() on its tick. gaze/test/tripletap-test.py runs both
without a headset."""
import sys
import threading
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from recorder.button import find_button, read_input_devices, ButtonReader  # noqa: E402

TAPS = 3
TAP_GAP_S = 0.5    # each press this soon after the one before it


class TripleTap:
    """Presses' times (seconds, one clock) in; True at the third of three, each within gap_s of the one
    before. It starts over then, so a fourth press begins a new count."""

    def __init__(self, taps=TAPS, gap_s=TAP_GAP_S):
        self.taps, self.gap_s = taps, gap_s
        self.times = []

    def press(self, t):
        if self.times and t - self.times[-1] > self.gap_s:
            self.times = []
        self.times.append(t)
        if len(self.times) < self.taps:
            return False
        self.times = []
        return True


class Watcher:
    """The headset button, read while start()ed: fired() is True once after three quick presses.
    find: the button's event device or None (find_button's); reader: makes the ButtonReader
    (tests pass their own)."""

    def __init__(self, log, find=lambda: find_button(read_input_devices()), reader=ButtonReader):
        self.log, self._find, self._make = log, find, reader
        self._reader = None
        self._fired = threading.Event()
        self._missing_said = False

    @property
    def running(self):
        return self._reader is not None

    def start(self):
        if self._reader:
            return
        path = self._find()
        if not path:
            if not self._missing_said:
                self.log("headset button: not found, so three presses can't close the panel")
            self._missing_said = True
            return
        taps = TripleTap()
        self._fired.clear()

        def down(t):
            if taps.press(t):
                self._fired.set()
        self._reader = self._make(path, lambda gesture: None, log=self.log, on_down=down).start()

    def stop(self):
        if self._reader:
            self._reader.stop(wait=False)
            self._reader = None
        self._fired.clear()

    def fired(self):
        if not self._fired.is_set():
            return False
        self._fired.clear()
        return True
