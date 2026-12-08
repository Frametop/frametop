"""Frametop Settings' Hand tracking engine (QuestEngine.qml, on the Hands page): Frametop's own hand
model, or Meta's Quest 3 hand model from the wearer's own Quest (user, 2026-12-06: "add a simple set of
instructions on where users need to put the quest 3 model into their headset so that we can turn on the
quest hand tracking engine for them as well as make an option for them to use it instead of v30a").

Nothing of Meta's ships with Frametop (hands/quest/README.md): the wearer copies the model files into a
private folder on the headset, ~/.local/share/frametop-research/quest3 unless HANDS_QUEST names another.
Picking the Quest model splits them once with hands/quest/convert.py (the backbone for the NPU, the heads
for the CPU), sets HANDS_ENGINE=quest in frametop.conf and restarts hand tracking; picking Frametop's sets
HANDS_ENGINE=frametop, and takes out a HANDS_QUEST that names the default folder: ft-hands lets the Quest
model refine Frametop's hands whenever HANDS_QUEST is set, so Frametop's model was never alone and the
switch did nothing you could see (user, 2026-12-07: "Hot swapping didn't seem to work"). The Quest engine
finds that folder by itself. ft-hands reads both as it starts (hands/track/main.cpp).

The NPU runs either Frametop's landmark model or the Quest model's backbone (npu/install.sh install
[--quest]); its unit names quest_serve.py when it serves the Quest backbone (npu/quest/tree.sh). A switch
moves it too when ft-npud is installed and serves the other one (move_npu: root.sh through pkexec, which
asks for the password, as the Bluetooth fixes do): on its own it stayed where it was, so Frametop's model
ran on the CPU after a switch back (user, 2026-12-07, a password prompt with each switch). Cancelled or
failed, the engine still switches and the page shows the command to run.

Plain functions for the folder, and QuestEngine, the page's object ("backend.questEngine"), which gets
frametop.conf, the restart and the converter from ft_input_settings' Backend, so
input-settings/test/test_quest_engine.py runs it without a headset.
"""
import os
import shlex
import subprocess
import sys
import threading

from PySide6.QtCore import Property, QObject, Signal, Slot

HERE = os.path.dirname(os.path.realpath(__file__))
REPO = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(REPO, "hands"))
import handsnpu  # noqa: E402  (where ft-npud's unit is, from the host and from the container)

ENGINE_KEY = "HANDS_ENGINE"
FOLDER_KEY = "HANDS_QUEST"
DEFAULT_FOLDER = os.path.join("~", ".local", "share", "frametop-research", "quest3")   # main.cpp's
CONVERT = os.path.join(REPO, "hands", "quest", "convert.py")
CONVERT_TIMEOUT = 300   # s; it takes seconds on the Frame
NPU_TIMEOUT = 300       # s: the password prompt, then root.sh (about 10 s)
# convert.py needs numpy: the image's venv has it, the python3 Settings runs as (scripts/in-box puts the
# host's PATH first) doesn't. A source install has no image venv: its Pythons with numpy are the ones its
# builds made, in SOURCE_PYTHONS' order (hands/quest/extract.sh picks from the same list).
VENV_PYTHON = "/opt/frametop/venv/bin/python3"
SOURCE_PYTHONS = ("npu/build/tree/python/bin/python3",   # NPU hand tracking's own CPython (npu/build.sh)
                  "voice/build/venv/bin/python3",        # Frametop Voice's
                  "gaze/tracker/build/venv/bin/python3")  # our eye tracker's
NO_NUMPY = ("this Frametop has no Python with numpy for convert.py. On a source install, "
            "npu/build.sh builds one (or install the prebuilt release: get.sh --release)")
# What the wearer brings (questhands.h, convert.py) and what convert.py writes from it.
MODELS = ("1view", "2view", "scale")
NEEDED = tuple(f"fwdpe_{m}{v}.onnx" for m in MODELS for v in ("", "_int8")) + ("hand_model.json",)
SPLIT = ("quest_backbone.npz", "quest_backbone.id") + tuple(f"fwdpe_{m}_head.onnx" for m in MODELS)


def folder(conf):
    """The model folder: HANDS_QUEST, else the default, with ~ expanded."""
    return os.path.expanduser(conf.get(FOLDER_KEY) or DEFAULT_FOLDER)


def missing(path):
    """The model files the wearer still has to copy into PATH, in NEEDED's order."""
    return [name for name in NEEDED if not os.path.isfile(os.path.join(path, name))]


def split_current(path):
    """Whether convert.py's files are in PATH and newer than every model file they come from."""
    try:
        newest_source = max(os.path.getmtime(os.path.join(path, n)) for n in NEEDED if n.endswith(".onnx"))
        return all(os.path.getmtime(os.path.join(path, n)) >= newest_source for n in SPLIT)
    except (OSError, ValueError):
        return False


def npu_serves(roots=None):
    """What ft-npud serves, from its installed unit: "quest" (the Quest backbone), "frametop" (Frametop's
    landmark model) or "" (not installed)."""
    for root in handsnpu.ROOTS if roots is None else roots:
        try:
            with open(root + handsnpu.UNIT) as f:
                return "quest" if "quest_serve.py" in f.read() else "frametop"
        except OSError:
            continue
    return ""


def numpy_python(root=REPO, venv=VENV_PYTHON):
    """A Python with numpy, for convert.py: the image's venv, else a source install's (SOURCE_PYTHONS), or
    None."""
    for python in (venv, *(os.path.join(root, p) for p in SOURCE_PYTHONS)):
        if os.access(python, os.X_OK):
            return python
    return None


def convert(path, timeout=CONVERT_TIMEOUT):
    """Run convert.py on PATH with a Python that has numpy (numpy_python). None when it worked, else why
    not (its last line of output), for the page."""
    python = numpy_python()
    if python is None:
        return NO_NUMPY
    try:
        r = subprocess.run([python, CONVERT, path], capture_output=True, text=True, timeout=timeout)
    except (OSError, subprocess.TimeoutExpired) as e:
        return str(e)
    if r.returncode == 0:
        return None
    lines = (r.stderr or r.stdout).strip().splitlines()
    return lines[-1] if lines else f"convert.py stopped ({r.returncode})"


def move_npu(engine, path, run, root=REPO, uid=None):
    """Have ft-npud serve ENGINE's model: Frametop's landmark model, or the Quest backbone from PATH (tree.sh
    makes that tree as the user first). run(*cmd, timeout=) runs a command on the host, as
    ft_input_settings.host does; root.sh goes through pkexec, which asks for the password. None when it's
    in place, else why not, for the page."""
    tree = os.path.join(root, "npu", "build", "tree")
    if not os.path.isfile(os.path.join(tree, "ft-npud.service")):
        return "this Frametop has no NPU tree (npu/build/tree)"
    if engine == "quest":
        r = run("/usr/bin/bash", os.path.join(root, "npu", "quest", "tree.sh"), tree, path, timeout=120)
        if r.returncode != 0:
            return last_line(r, "npu/quest/tree.sh")
        tree += "-quest"
    r = run("pkexec", "/usr/bin/bash", os.path.join(root, "npu", "root.sh"), "install", tree,
            str(os.getuid() if uid is None else uid), timeout=NPU_TIMEOUT)
    if r.returncode in (0, 3):   # (3: in place, ft-npud starting)
        return None
    if r.returncode in (126, 127):   # pkexec: the password dialog dismissed, or not allowed
        return "the password wasn't given"
    return last_line(r, "npu/root.sh")


def last_line(r, what):
    lines = (r.stderr or r.stdout or "").strip().splitlines()
    return lines[-1] if lines else f"{what} stopped ({r.returncode})"


class QuestEngine(QObject):
    """The page's state. read_conf() reads frametop.conf, write_conf(key, value) sets one of its keys,
    restart() restarts hand tracking if it runs (True when it does), say(text, problem) speaks in the
    window, run_convert(path) splits the model (convert's contract), npu() says what ft-npud serves,
    move_npu(engine, path) has it serve that engine's model (move_npu's contract; None: the page can't)."""
    changed = Signal()
    _done = Signal(str, bool)   # from the worker thread: what to say, and whether it's a problem

    def __init__(self, read_conf, write_conf, restart, say, run_convert=convert, npu=npu_serves,
                 command_root=REPO, spawn=None, move_npu=None, parent=None):
        super().__init__(parent)
        self._read_conf, self._write_conf, self._restart, self._say = read_conf, write_conf, restart, say
        self._run_convert, self._npu, self._root = run_convert, npu, command_root
        self._move_npu = move_npu
        self._spawn = spawn or (lambda work: threading.Thread(target=work, daemon=True).start())
        self._busy = ""
        self._done.connect(self._finish)

    @Property("QVariant", notify=changed)
    def view(self):
        """{engine: "frametop" or "quest", folder, missing: [names], ready (nothing missing), split
        (convert.py's files current), npu ("quest", "frametop" or ""), npuCommand, frametopCommand,
        extraPoints (HANDS_QUEST set while Frametop's engine runs), busy (what's happening, or "")}."""
        conf = self._read_conf()
        path = folder(conf)
        gone = missing(path)
        engine = "quest" if conf.get(ENGINE_KEY) == "quest" else "frametop"
        install = shlex.quote(os.path.join(self._root, "npu", "install.sh"))   # for a terminal: quoted
        return {"engine": engine, "folder": path, "missing": gone, "ready": not gone,
                "split": not gone and split_current(path), "npu": self._npu(),
                "npuCommand": f"{install} install --quest" + ("" if path == os.path.expanduser(DEFAULT_FOLDER)
                                                              else f" {shlex.quote(path)}"),
                "frametopCommand": f"{install} install",
                "extraPoints": engine == "frametop" and bool(conf.get(FOLDER_KEY)),
                "busy": self._busy}

    @Slot()
    def refresh(self):
        self.changed.emit()

    @Slot()
    def makeFolder(self):
        """Make the model folder (yours alone) so there's somewhere to copy the files to."""
        path = folder(self._read_conf())
        try:
            os.makedirs(path, mode=0o700, exist_ok=True)
        except OSError as e:
            self._say(f"Couldn't make {path}: {e.strerror}", True)
            return
        self._say(f"Copy the Quest 3 model files into {path}", False)
        self.changed.emit()

    @Slot(str)
    def use(self, engine):
        """Run hand tracking on ENGINE ("quest" or "frametop"), off the UI thread (the restart waits on the
        host): the Quest model's files are split first when they aren't yet. Whatever happens, the page hears
        how it went and is free again."""
        if self._busy or engine not in ("quest", "frametop"):
            return
        path = folder(self._read_conf())
        gone = missing(path) if engine == "quest" else []
        if gone:
            self._say(f"The Quest 3 model isn't all there yet: {', '.join(gone)} missing from {path}", True)
            self.changed.emit()
            return
        split = engine == "quest" and not split_current(path)
        serves = self._npu() if self._move_npu else ""
        move = bool(serves) and serves != engine
        self._busy = ("Preparing the Quest 3 model (a few seconds)…" if split
                      else "Moving the NPU: it asks for your password…" if move else "Restarting hand tracking…")
        self.changed.emit()

        def work():
            try:
                problem = self._run_convert(path) if split else None
                if problem:
                    self._done.emit(f"Couldn't prepare the Quest 3 model: {problem}", True)
                else:
                    self._done.emit(*self._switch(engine, path, move))
            except Exception as e:   # noqa: BLE001  (anything: the page mustn't stay busy)
                self._done.emit(f"Couldn't switch the hand tracking engine: {e}", True)
        self._spawn(work)

    def _switch(self, engine, path, move):
        """Write the engine, move the NPU to it (`move`), and restart hand tracking; what to say, and whether
        it's a problem (the NPU left where it was)."""
        self._write_conf(ENGINE_KEY, engine)
        conf = self._read_conf()
        if engine == "frametop" and conf.get(FOLDER_KEY) and folder(conf) == os.path.expanduser(DEFAULT_FOLDER):
            self._write_conf(FOLDER_KEY, "")   # (the default: Frametop's model alone, the Quest engine still finds it)
        name = "Meta's Quest 3 model" if engine == "quest" else "Frametop's model"
        stuck = self._move_npu(engine, path) if move else None   # (before the restart: ft-hands finds it there)
        text = f"Hand tracking engine: {name}" + (", NPU moved" if move and not stuck else "") + (
            ", hand tracking restarted" if self._restart() else " (used when hand tracking starts)")
        if stuck:
            text += f". The NPU didn't move ({stuck}): the page shows the command for it"
        return text, bool(stuck)

    def _finish(self, text, problem):
        self._busy = ""
        self._say(text, problem)
        self.changed.emit()
