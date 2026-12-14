"""Frametop Settings' Hand tracking engine (quest_engine.py, QuestEngine.qml on the Hands page), offline:
which Quest 3 model files are missing, whether convert.py's split is current, what ft-npud serves, picking
the Quest model (refused while files are missing, split first when it isn't current, a failed split
leaves the engine alone) and Frametop's, agreeing with ft-hands' setting names and default folder
(hands/track/main.cpp) and convert.py's outputs, and the page loading with its choices. HOME is a
temporary directory; nothing restarts and convert.py doesn't run. Needs PySide6 (the page's test:
Kirigami too; the image's python3).
Run: python3 input-settings/test/test_quest_engine.py"""
import os
import sys
import tempfile
import time
import unittest
from pathlib import Path

HOME = tempfile.mkdtemp()
os.environ["HOME"] = HOME
os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "input-settings"))
sys.path.insert(0, str(ROOT / "settings"))
import ft_input_settings as fis  # noqa: E402
import ft_settings  # noqa: E402  (Frametop Settings, the window the page is in)
import quest_engine as qe  # noqa: E402
from PySide6.QtCore import QObject  # noqa: E402
from PySide6.QtGui import QGuiApplication  # noqa: E402
from PySide6.QtQml import QQmlApplicationEngine  # noqa: E402

APP = QGuiApplication.instance() or QGuiApplication([])
MAIN = (ROOT / "hands" / "track" / "main.cpp").read_text()
CONVERT = (ROOT / "hands" / "quest" / "convert.py").read_text()
EXTRACT_SH = (ROOT / "hands" / "quest" / "extract.sh").read_text()


def touch(path, names, when=None):
    os.makedirs(path, exist_ok=True)
    for n in names:
        Path(path, n).write_text("x")
        if when is not None:
            os.utime(Path(path, n), (when, when))


class Agrees(unittest.TestCase):
    def test_with_ft_hands_and_convert(self):
        for key in (qe.ENGINE_KEY, qe.FOLDER_KEY):
            self.assertIn(f'setting("{key}")', MAIN)
        self.assertIn('engine == "quest"', MAIN)
        self.assertIn('"' + qe.DEFAULT_FOLDER + '"', MAIN)
        self.assertIn('quest_dir.rfind("~/", 0) == 0', MAIN)   # ft-hands reads ~/ as folder() does
        self.assertIn("quest_backbone.npz", CONVERT)
        self.assertIn("quest_backbone.id", CONVERT)
        self.assertIn("fwdpe_{name}_head.onnx", CONVERT)
        self.assertIn("MODELS = ('1view', '2view', 'scale')", CONVERT)


class NumpyPython(unittest.TestCase):
    """A source install has no image venv: convert.py runs with a Python its builds made, or the page says why."""

    def setUp(self):
        self.root = tempfile.mkdtemp()
        self.venv = os.path.join(self.root, "no-image-venv", "python3")

    def make(self, rel):
        path = os.path.join(self.root, rel)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        Path(path).write_text("")
        os.chmod(path, 0o755)
        return path

    def test_image_venv_first(self):
        self.make(qe.SOURCE_PYTHONS[0])
        venv = self.make("opt/venv/bin/python3")
        self.assertEqual(qe.numpy_python(self.root, venv), venv)

    def test_source_pythons_in_order(self):
        self.assertIsNone(qe.numpy_python(self.root, self.venv))
        for rel in reversed(qe.SOURCE_PYTHONS):   # each one made comes before the ones after it in the list
            made = self.make(rel)
            self.assertEqual(qe.numpy_python(self.root, self.venv), made)

    def test_none_says_how(self):
        real = qe.numpy_python
        qe.numpy_python = lambda: None
        try:
            self.assertEqual(qe.convert(self.root), qe.NO_NUMPY)
        finally:
            qe.numpy_python = real

    def test_extract_sh_picks_from_the_same_list(self):
        self.assertIn("for p in " + " ".join(qe.SOURCE_PYTHONS) + "; do", EXTRACT_SH)


class Folder(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()

    def test_folder_default_and_set(self):
        self.assertEqual(qe.folder({}), os.path.join(HOME, ".local/share/frametop-research/quest3"))
        self.assertEqual(qe.folder({"HANDS_QUEST": "~/q"}), os.path.join(HOME, "q"))

    def test_missing_in_order(self):
        self.assertEqual(qe.missing(self.dir), list(qe.NEEDED))
        touch(self.dir, ["hand_model.json", "fwdpe_1view.onnx"])
        self.assertEqual(qe.missing(self.dir), [n for n in qe.NEEDED if n not in ("hand_model.json", "fwdpe_1view.onnx")])

    def test_split_current(self):
        now = time.time()
        touch(self.dir, qe.NEEDED, now - 100)
        self.assertFalse(qe.split_current(self.dir))
        touch(self.dir, qe.SPLIT, now - 50)
        self.assertTrue(qe.split_current(self.dir))
        touch(self.dir, ["fwdpe_2view_int8.onnx"], now)   # a model file replaced: split again
        self.assertFalse(qe.split_current(self.dir))

    def test_npu_serves(self):
        self.assertEqual(qe.npu_serves(roots=(self.dir,)), "")
        unit = Path(self.dir + qe.handsnpu.UNIT)
        unit.parent.mkdir(parents=True)
        unit.write_text("ExecStart=/var/lib/ft-npud/app/npud/hnet_serve.py\n")
        self.assertEqual(qe.npu_serves(roots=(self.dir,)), "frametop")
        # a unit from before 2026-12-12, when the Quest backbone was served in FP16 too
        unit.write_text("ExecStart=/var/lib/ft-npud/python/bin/python3 -I -B /var/lib/ft-npud/quest/quest_serve.py\n")
        self.assertEqual(qe.npu_serves(roots=("/nonexistent", self.dir)), "quest")
        unit.write_text("ExecStart=/var/lib/ft-npud/python/bin/python3 -I -B /var/lib/ft-npud/quest/int8/serve.py\n")
        self.assertEqual(qe.npu_serves(roots=(self.dir,)), "quest")


class Engine(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.conf = {"HANDS_QUEST": self.dir}
        self.said, self.restarts, self.converts = [], [], []
        self.problem = None

        def run_convert(path):
            self.converts.append(path)
            if not self.problem:
                touch(path, qe.SPLIT)
            return self.problem
        self.e = qe.QuestEngine(read_conf=lambda: dict(self.conf), write_conf=self.conf.__setitem__,
                                restart=lambda: self.restarts.append(1) or True,
                                say=lambda t, bad: self.said.append((t, bad)), run_convert=run_convert,
                                npu=lambda: "", command_root="/r", spawn=lambda work: work())

    def test_view(self):
        v = self.e.view
        self.assertEqual((v["engine"], v["ready"], v["split"], v["folder"]), ("frametop", False, False, self.dir))
        self.assertEqual(v["npuCommand"], f"/r/npu/install.sh install --quest {self.dir}")
        self.assertEqual(v["frametopCommand"], "/r/npu/install.sh install")
        self.assertTrue(v["extraPoints"])   # HANDS_QUEST set while Frametop's engine runs
        del self.conf["HANDS_QUEST"]
        self.assertEqual(self.e.view["npuCommand"], "/r/npu/install.sh install --quest")
        self.assertFalse(self.e.view["extraPoints"])

    def test_quest_refused_while_files_missing(self):
        touch(self.dir, qe.NEEDED[:3])
        self.e.use("quest")
        self.assertNotIn("HANDS_ENGINE", self.conf)
        self.assertEqual((self.converts, self.restarts), ([], []))
        self.assertTrue(self.said[-1][1])
        self.assertIn("hand_model.json", self.said[-1][0])

    def test_quest_splits_then_switches(self):
        touch(self.dir, qe.NEEDED, time.time() - 100)
        self.e.use("quest")
        self.assertEqual((self.conf["HANDS_ENGINE"], self.converts, len(self.restarts)), ("quest", [self.dir], 1))
        self.assertEqual(self.said[-1], ("Hand tracking engine: Meta's Quest 3 model, hand tracking restarted", False))
        self.assertEqual(self.e.view["busy"], "")
        self.e.use("quest")   # already split: no second conversion
        self.assertEqual(self.converts, [self.dir])

    def test_failed_split_leaves_the_engine(self):
        touch(self.dir, qe.NEEDED)
        self.problem = "fwdpe_2view.onnx: not the model this was written for"
        self.e.use("quest")
        self.assertNotIn("HANDS_ENGINE", self.conf)
        self.assertEqual(self.restarts, [])
        self.assertEqual(self.said[-1], ("Couldn't prepare the Quest 3 model: " + self.problem, True))
        self.assertEqual(self.e.view["busy"], "")

    def test_back_to_frametop(self):
        self.conf["HANDS_ENGINE"] = "quest"
        self.e.use("frametop")
        self.assertEqual((self.conf["HANDS_ENGINE"], len(self.restarts)), ("frametop", 1))
        self.e.use("other")
        self.assertEqual(len(self.restarts), 1)

    def test_a_switch_moves_the_npu_first(self):
        # ft-npud serving the other model: moved (before the restart, so ft-hands finds it there); the same
        # one, or none installed: left alone
        log, serves = [], ["quest"]
        e = qe.QuestEngine(read_conf=lambda: dict(self.conf), write_conf=self.conf.__setitem__,
                           restart=lambda: log.append("restart") or True, say=lambda t, bad: self.said.append((t, bad)),
                           npu=lambda: serves[0], spawn=lambda work: work(),
                           move_npu=lambda engine, path: log.append(("move", engine, path)) or None)
        self.conf["HANDS_ENGINE"] = "quest"
        e.use("frametop")
        self.assertEqual(log, [("move", "frametop", self.dir), "restart"])
        self.assertEqual(self.said[-1], ("Hand tracking engine: Frametop's model, NPU moved, hand tracking restarted", False))
        for serves[0] in ("frametop", ""):
            log.clear()
            e.use("frametop")
            self.assertEqual(log, ["restart"])

    def test_a_cancelled_npu_move_still_switches(self):
        e = qe.QuestEngine(read_conf=lambda: dict(self.conf), write_conf=self.conf.__setitem__, restart=lambda: True,
                           say=lambda t, bad: self.said.append((t, bad)), npu=lambda: "quest", spawn=lambda work: work(),
                           move_npu=lambda engine, path: "the password wasn't given")
        self.conf["HANDS_ENGINE"] = "quest"
        e.use("frametop")
        self.assertEqual(self.conf["HANDS_ENGINE"], "frametop")
        self.assertTrue(self.said[-1][1])
        self.assertIn("the password wasn't given", self.said[-1][0])
        self.assertEqual(e.view["busy"], "")

    def test_move_npu_commands(self):
        root = tempfile.mkdtemp()
        touch(os.path.join(root, "npu", "build", "tree"), ["ft-npud.service"])
        ran, codes = [], [0]

        class Done:
            def __init__(self, code):
                self.returncode, self.stdout, self.stderr = code, "", "boom" if code not in (0, 3) else ""

        def run(*cmd, timeout):
            ran.append(cmd)
            return Done(codes.pop(0) if codes else 0)
        tree = os.path.join(root, "npu", "build", "tree")
        root_sh = ("pkexec", "/usr/bin/bash", os.path.join(root, "npu", "root.sh"), "install")
        self.assertIsNone(qe.move_npu("frametop", self.dir, run, root=root, uid=1000))
        self.assertEqual(ran, [root_sh + (tree, "1000")])
        ran.clear()
        codes[:] = [0, 3]   # (3: in place, starting)
        self.assertIsNone(qe.move_npu("quest", self.dir, run, root=root, uid=1000))
        self.assertEqual(ran, [("/usr/bin/bash", os.path.join(root, "npu", "quest", "tree.sh"), tree, self.dir),
                               root_sh + (tree + "-quest", "1000")])
        codes[:] = [126]
        self.assertEqual(qe.move_npu("frametop", self.dir, run, root=root), "the password wasn't given")
        codes[:] = [1]
        self.assertEqual(qe.move_npu("quest", self.dir, run, root=root), "boom")   # tree.sh failed: no pkexec
        self.assertEqual(ran[-1][0], "/usr/bin/bash")
        self.assertIn("no NPU tree", qe.move_npu("quest", self.dir, run, root=self.dir))

    def test_back_to_frametop_drops_the_default_folder(self):
        # HANDS_QUEST set makes ft-hands refine Frametop's hands with the Quest model: at the default
        # folder it's taken out, so Frametop's model runs alone and the Quest engine still finds it
        default = os.path.join(HOME, ".local/share/frametop-research/quest3")
        for given in (default, "~/.local/share/frametop-research/quest3"):
            self.conf.update(HANDS_ENGINE="quest", HANDS_QUEST=given)
            self.e.use("frametop")
            self.assertEqual((self.conf["HANDS_ENGINE"], self.conf["HANDS_QUEST"]), ("frametop", ""))
            self.assertEqual(qe.folder(self.conf), default)
        self.conf.update(HANDS_ENGINE="quest", HANDS_QUEST=self.dir)   # another folder: kept (the page's hint)
        self.e.use("frametop")
        self.assertEqual(self.conf["HANDS_QUEST"], self.dir)
        self.assertTrue(self.e.view["extraPoints"])

    def test_a_failing_switch_frees_the_page(self):
        def broken(key, value):
            raise OSError(28, "No space left on device")
        self.e._write_conf = broken
        self.e.use("frametop")
        self.assertEqual(self.e.view["busy"], "")
        self.assertTrue(self.said[-1][1])
        self.assertIn("No space left", self.said[-1][0])

    def test_commands_quoted(self):
        self.conf["HANDS_QUEST"] = os.path.join(self.dir, "my quest; rm -rf x")
        e = qe.QuestEngine(read_conf=lambda: dict(self.conf), write_conf=self.conf.__setitem__, restart=lambda: True,
                           say=lambda t, bad: None, npu=lambda: "", command_root="/my frametop", spawn=lambda w: w())
        import shlex
        self.assertEqual(shlex.split(e.view["npuCommand"]),
                         ["/my frametop/npu/install.sh", "install", "--quest", self.conf["HANDS_QUEST"]])
        self.assertEqual(shlex.split(e.view["frametopCommand"]), ["/my frametop/npu/install.sh", "install"])


class Page(unittest.TestCase):
    def test_page_loads(self):
        class Done:
            returncode, stdout, stderr = 1, "", ""
        fis.host = lambda *cmd, timeout=20: Done()
        b = fis.Backend()
        b._send = lambda text, to=fis.RELAY: True
        errors = []
        engine = QQmlApplicationEngine()
        engine.warnings.connect(lambda ws: errors.extend(w.toString() for w in ws))
        ft_settings.load(engine, ft_settings.Settings(start="hands", backends={"input": b}))
        if not engine.rootObjects():
            self.skipTest("Frametop Settings didn't load here (no Kirigami?): " + "; ".join(errors[:3]))
        for _ in range(20):
            APP.processEvents()
        self.assertEqual([e for e in errors if "QuestEngine.qml" in e], [])
        window = engine.rootObjects()[0]
        self.assertIsNotNone(window.findChild(QObject, "handsEngineChoices"))
        self.assertIn("missing", window.findChild(QObject, "questModelState").property("text"))
        self.assertTrue(window.findChild(QObject, "questSteps").property("expanded"))
        self.assertIn("github.com/Frametop/frametop/releases", window.findChild(QObject, "questDownload").property("text"))
        self.assertTrue(window.findChild(QObject, "questNpuCommand").property("text").endswith("install --quest"))

        # The hand model picker: folded to one greyed line with the Quest engine, back with Frametop's.
        def shown(engine_name):
            fis.write_conf_value("HANDS_ENGINE", engine_name)
            b.questEngine.refresh()
            for _ in range(5):
                APP.processEvents()
            fold = window.findChild(QObject, "handModelFolded")
            picker = window.findChild(QObject, "handModelPicker")
            return fold.property("visible"), fold.property("enabled"), picker.property("visible")
        self.assertEqual(shown("quest"), (True, False, False))
        self.assertEqual(shown("frametop"), (False, False, True))


if __name__ == "__main__":
    unittest.main()
