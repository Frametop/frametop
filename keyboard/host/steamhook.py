"""Full Keyboard as Steam's keyboard too: steamhook.js in Steam's UI, driven from a thread.

The thread keeps one connection to Steam's SharedJSContext (steam/steamui.py), installs the
hook, and polls it every POLL seconds, which renews its lease and says whether Frametop's
keyboard is in service (shut): Steam's own then stays shut, and what Steam asks its keyboard for
comes back as an ask for Full Keyboard. What happens comes back to the main loop through
results(), and fileno() becomes readable when there's some.

While Steam isn't reachable it tries again every RETRY seconds; Steam's own keyboard is untouched
meanwhile, since an unrenewed hook takes itself out after LEASE_MS.
"""
import json
import os
import queue
import sys
import threading
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent.parent / "steam"))
import steamui  # noqa: E402

POLL = 0.1
RETRY = 2.0
LEASE_MS = 1500
SOURCE = HERE / "steamhook.js"
GLOBAL = "globalThis.__frametopKeyboardV1"


class SteamHook:
    def __init__(self, session_factory=steamui.Session, source=None):
        self.session_factory = session_factory
        self.source = source if source is not None else SOURCE.read_text()
        self.shut = False   # Frametop's keyboard is in service: Steam's own stays shut (the main loop sets it)
        self.out = queue.Queue()
        self.wake_r, self.wake_w = os.pipe2(os.O_NONBLOCK | os.O_CLOEXEC)
        self.stopping = threading.Event()
        self.thread = threading.Thread(target=self._run, name="steam-hook", daemon=True)

    def start(self):
        self.thread.start()

    def fileno(self):
        return self.wake_r

    def results(self):
        """What the thread produced since the last call: ("steam", True|False) when the hook went
        in or Steam went away, ("kept", N) when it kept Steam's keyboard shut N times, ("ask",)
        when Steam asked for a keyboard, ("done",) when it put its own away after an ask,
        ("button",) when SteamOS's keyboard button was pressed for one of the Frame's windows."""
        try:
            while os.read(self.wake_r, 4096):
                pass
        except BlockingIOError:
            pass
        out = []
        while True:
            try:
                out.append(self.out.get_nowait())
            except queue.Empty:
                return out

    def stop(self, timeout=3):
        """Takes the hook out of Steam at once and ends the thread."""
        self.stopping.set()
        if self.thread.is_alive():
            self.thread.join(timeout=timeout)
        if self.thread.is_alive():
            return   # still in a call to Steam: its pipe stays, since the thread may yet write to it
        for fd in (self.wake_r, self.wake_w):
            try:
                os.close(fd)
            except OSError:
                pass

    def _post(self, item):
        self.out.put(item)
        try:
            os.write(self.wake_w, b"x")
        except BlockingIOError:
            pass  # already readable
        except OSError:
            pass  # stopped: nobody reads it

    def _run(self):
        while not self.stopping.is_set():
            session = None
            try:
                session = self.session_factory()
                if session.evaluate(f"({self.source})(globalThis, {LEASE_MS})") is not True:
                    raise steamui.SteamUnreachable("the hook didn't go in")
                self._post(("steam", True))
                self._serve(session)
                session.evaluate(f"{GLOBAL}?.dispose()")   # stopping: out at once, not at lease's end
            except steamui.SteamUnreachable:
                pass
            finally:
                if session is not None:
                    self._post(("steam", False))
                    try:
                        session.close()
                    except OSError:
                        pass
            self.stopping.wait(RETRY)

    def _serve(self, session):
        """Polls until Steam goes away (SteamUnreachable) or stop()."""
        while not self.stopping.is_set():
            state = session.evaluate(f"{GLOBAL}?.poll({json.dumps(bool(self.shut))}) ?? null")
            if state is None:
                raise steamui.SteamUnreachable("the hook is gone (Steam's UI reloaded)")
            kept = state.get("kept") if isinstance(state, dict) else None
            if isinstance(kept, int) and kept > 0:
                self._post(("kept", kept))
            for word in ("ask", "done", "button"):
                if isinstance(state, dict) and state.get(word) is True:
                    self._post((word,))
            self.stopping.wait(POLL)
