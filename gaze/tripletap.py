"""The headset's button (the aux button, on its right side) on the gaze service's panel: one press
clicks (takes the dot, as a left click does), three quick presses close the panel. It's the way
through a calibration for someone with controllers only, whose presses (a click, Enter, a pinch)
the panel can't take (user, 2026-12-07: "implement the ability to close the calibration with the
triple aux", then "make sure that users know that they can click using that").

Taps tells the two apart; Watcher reads the button (recorder/button.py's ButtonReader: shared,
never grabbed, so SteamVR and the input relay still see each press) on a thread while a panel is
up, and the gaze service's loop asks it gesture() on its tick. A single press waits TAP_GAP_S for
a second before it counts as a click. gaze/test/tripletap-test.py runs both without a headset."""
import sys
import threading
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from recorder.button import find_button, read_input_devices, ButtonReader  # noqa: E402

TAPS = 3
TAP_GAP_S = 0.5    # each press this soon after the one before it


class Taps:
    """Presses' times in (press(t), on one clock), what they meant out (due(now)): "close" at the third
    of three, each within gap_s of the one before; "click" once a lone press has gone gap_s with no
    other. Two presses and then none: nothing (neither a click nor a close)."""

    def __init__(self, taps=TAPS, gap_s=TAP_GAP_S):
        self.taps, self.gap_s = taps, gap_s
        self.times, self.out = [], []

    def _settle(self):
        if len(self.times) == 1:
            self.out.append("click")
        self.times = []

    def press(self, t):
        if self.times and t - self.times[-1] > self.gap_s:
            self._settle()
        self.times.append(t)
        if len(self.times) >= self.taps:
            self.out.append("close")
            self.times = []

    def due(self, now):
        if self.times and now - self.times[-1] > self.gap_s:
            self._settle()
        return self.out.pop(0) if self.out else None


class Watcher:
    """The headset button, read while start()ed: gesture() gives "click" or "close" once each (Taps').
    find: the button's event device or None (find_button's); reader: makes the ButtonReader
    (tests pass their own); clock: Taps' now, the reader's on_down clock (time.monotonic)."""

    def __init__(self, log, find=lambda: find_button(read_input_devices()), reader=ButtonReader,
                 clock=time.monotonic):
        self.log, self._find, self._make, self._clock = log, find, reader, clock
        self._reader = None
        self._lock = threading.Lock()
        self._taps = Taps()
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
                self.log("headset button: not found, so its presses can't click or close the panel")
            self._missing_said = True
            return
        taps = Taps()
        with self._lock:
            self._taps = taps

        def down(t):   # (into this start's Taps: a reader stop()ped without waiting may still see a press)
            with self._lock:
                taps.press(t)
        self._reader = self._make(path, lambda gesture: None, log=self.log, on_down=down).start()

    def stop(self):
        if self._reader:
            self._reader.stop(wait=False)
            self._reader = None
        with self._lock:
            self._taps = Taps()

    def gesture(self):
        with self._lock:
            return self._taps.due(self._clock())
