"""The glass over Full Keyboard (keyboard/glass/ft-kbglass.cpp), as ft-kbhost runs it: an invisible
overlay outside the dashboard. It reports virtual lasers as "SIDE VERB [X Y Z]" and signals
when a real controller ("native") or the dashboard ("dashboard") takes over.

Runs and talks to the program only; when it shows is host.py's. A glass that won't start, or
stops, is started again every RETRY seconds; typing with fingertips goes on without it.
"""
import os
import subprocess
from pathlib import Path

PROGRAM = Path(__file__).resolve().parents[1] / "glass" / "build" / "ft-kbglass"
RETRY = 5.0


class Glass:
    def __init__(self, program=PROGRAM, popen=subprocess.Popen):
        self.program, self.popen = program, popen
        self.process = None
        self.tried_at = None
        self.buffer = b""
        self.said = {}          # what it was last told, by word: "place", "shown", "hold"

    def running(self):
        return self.process is not None

    def fileno(self):
        return self.process.stdout.fileno()

    def start(self, now):
        """Starts it if it isn't running and is due a try; whether it was started."""
        if self.process or (self.tried_at is not None and now - self.tried_at < RETRY):
            return False
        self.tried_at = now
        try:
            self.process = self.popen([str(self.program)], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        except OSError:
            return False
        os.set_blocking(self.process.stdout.fileno(), False)
        os.set_blocking(self.process.stdin.fileno(), False)
        self.buffer = b""
        for word in ("place", "shown"):   # (where it was, for a new one)
            if word in self.said:
                self._write(self.said[word])
        return True

    def _write(self, line):
        if not self.process:
            return
        try:
            os.write(self.process.stdin.fileno(), line.encode() + b"\n")
        except OSError:
            pass  # gone, or stuck: receive() says so

    def _say(self, word, line):
        if self.said.get(word) != line:
            self.said[word] = line
            self._write(line)

    def place(self, matrix, width, height):
        numbers = [v for row in matrix for v in row] + [width, height]
        self._say("place", "place " + " ".join(f"{v:.5f}" for v in numbers))

    def show(self, shown):
        self._say("shown", "show" if shown else "hide")
        if not shown:
            self.said.pop("hold", None)   # (hiding ends a hold)

    def hold(self, held):
        """A handle drag began or ended: the glass stays put, wide, so the laser keeps meeting it."""
        if held or "hold" in self.said:
            self._say("hold", f"hold {int(held)}")
        if not held:
            self.said.pop("hold", None)

    def receive(self):
        """The words it said since the last call, each a list; None once it's gone."""
        out = []
        while True:
            try:
                data = os.read(self.fileno(), 65536)
            except BlockingIOError:
                return out
            except OSError:
                data = b""
            if not data:
                self.stop()
                return None
            self.buffer += data
            *lines, self.buffer = self.buffer.split(b"\n")
            out += [line.decode(errors="replace").split() for line in lines if line]

    def stop(self):
        process, self.process = self.process, None
        if not process:
            return
        process.stdin.close()   # it ends with its stdin
        try:
            process.wait(timeout=1)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()
        process.stdout.close()
