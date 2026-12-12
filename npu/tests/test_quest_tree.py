"""npu/quest/tree.sh, offline: it makes TREE-quest from a tree with the real ft-npud.service, with the wearer's
backbone's int8 weights at graphs/quest_backbone.npz (0600) and the unit's ExecStart running the int8 server on
them, the rest of the unit unchanged; it leaves the tree it copied alone, and refuses a model with no int8
backbone (there is no FP16 server any more), a missing backbone or a unit it doesn't know."""
import pathlib
import shutil
import stat
import subprocess
import tempfile
import unittest

REPO = pathlib.Path(__file__).resolve().parents[2]
TREE_SH = REPO / "npu/quest/tree.sh"
UNIT = REPO / "npu/ft-npud.service"


class QuestTree(unittest.TestCase):
    def setUp(self):
        self.tmp = pathlib.Path(tempfile.mkdtemp(prefix="ft-npud-quest-"))
        self.tree = self.tmp / "tree"
        (self.tree / "quest/int8").mkdir(parents=True)
        (self.tree / "quest/int8/serve.py").write_text("")
        (self.tree / "graphs").mkdir()
        (self.tree / "graphs/landmarks.npz").write_bytes(b"hdq")
        shutil.copy(UNIT, self.tree / "ft-npud.service")
        # in place of the tree's Python: extract.py MODEL_DIR OUT writes OUT if MODEL_DIR holds an int8 model
        python = self.tree / "python/bin/python3"
        python.parent.mkdir(parents=True)
        python.write_text('#!/bin/bash\n[[ "$1 $2 $3" == "-I -B "*/npu/quest/int8/extract.py ]] || exit 9\n'
                          'cp "$4/fwdpe_2view_int8.onnx" "$5"\n')
        python.chmod(0o755)
        self.model = self.tmp / "model"
        self.model.mkdir()
        (self.model / "quest_backbone.npz").write_bytes(b"backbone")
        (self.model / "fwdpe_2view_int8.onnx").write_bytes(b"int8")

    def tearDown(self):
        shutil.rmtree(self.tmp)

    def tree_sh(self):
        r = subprocess.run(["bash", str(TREE_SH), str(self.tree), str(self.model)], capture_output=True, text=True,
                           timeout=60)
        return r.returncode, r.stdout + r.stderr

    def serves(self, server, backbone):
        code, out = self.tree_sh()
        self.assertEqual(code, 0, out)
        dst = self.tmp / "tree-quest"
        npz = dst / "graphs/quest_backbone.npz"
        self.assertEqual(npz.read_bytes(), backbone)
        self.assertEqual(stat.S_IMODE(npz.stat().st_mode), 0o600)
        unit = (dst / "ft-npud.service").read_text()
        self.assertIn("ExecStart=/var/lib/ft-npud/python/bin/python3 -I -B /var/lib/ft-npud/%s \\\n"
                      "    --graph /var/lib/ft-npud/graphs/quest_backbone.npz \\\n" % server, unit)
        self.assertNotIn("hnet_serve.py", unit)
        # only those two lines differ, so the sandbox, the preflight and the rest stay the unit's
        before = UNIT.read_text().splitlines()
        changed = [(a, b) for a, b in zip(before, unit.splitlines()) if a != b]
        self.assertEqual(len(before), len(unit.splitlines()))
        self.assertEqual(len(changed), 2, changed)
        self.assertEqual((self.tree / "ft-npud.service").read_text(), UNIT.read_text())
        self.assertFalse((self.tree / "graphs/quest_backbone.npz").exists())
        self.assertFalse((self.tmp / "tree-quest.new").exists())
        self.assertFalse((dst / "int8.npz").exists())
        return out

    def test_the_quest_tree_serves_the_backbone_in_int8(self):
        self.assertNotIn("warning", self.serves("quest/int8/serve.py", b"int8"))

    def test_a_model_with_no_int8_backbone_is_refused(self):
        (self.model / "fwdpe_2view_int8.onnx").unlink()
        code, out = self.tree_sh()
        self.assertEqual(code, 1, out)
        self.assertIn("no int8 backbone", out)
        self.assertIn("runs on the CPU", out)
        self.assertFalse((self.tmp / "tree-quest").exists())
        self.assertFalse((self.tmp / "tree-quest.new").exists())
        self.assertEqual((self.tree / "ft-npud.service").read_text(), UNIT.read_text())

    def test_no_backbone_is_refused(self):
        (self.model / "quest_backbone.npz").unlink()
        code, out = self.tree_sh()
        self.assertEqual(code, 1, out)
        self.assertIn("convert.py", out)
        self.assertFalse((self.tmp / "tree-quest").exists())

    def test_a_unit_it_does_not_know_is_refused(self):
        unit = self.tree / "ft-npud.service"
        unit.write_text(unit.read_text().replace("hnet_serve.py", "other_serve.py"))
        code, out = self.tree_sh()
        self.assertEqual(code, 1, out)
        self.assertIn("ExecStart", out)
        self.assertFalse((self.tmp / "tree-quest").exists())


if __name__ == "__main__":
    unittest.main()
