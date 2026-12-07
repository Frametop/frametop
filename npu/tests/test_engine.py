"""npu/engine.sh, offline: the arguments install.sh passes to npu/install.sh install so an update keeps
ft-npud serving the engine in use. With HANDS_ENGINE=quest and the Quest backbone in its folder,
"--quest FOLDER"; otherwise nothing (Frametop's landmark model), saying why when the Quest engine is
set. A temp HOME and FRAMETOP_CONF; nothing touches the real config."""
import pathlib
import subprocess
import tempfile
import unittest

REPO = pathlib.Path(__file__).resolve().parents[2]
SCRIPT = REPO / "npu/engine.sh"
DEFAULT = ".local/share/frametop-research/quest3"


class Engine(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.home = pathlib.Path(self.tmp.name)
        self.conf = self.home / "frametop.conf"

    def tearDown(self):
        self.tmp.cleanup()

    def backbone(self, folder):
        folder.mkdir(parents=True, exist_ok=True)
        (folder / "quest_backbone.npz").write_bytes(b"npz")
        return folder

    def run_with(self, conf):
        if conf is not None:
            self.conf.write_text(conf)
        r = subprocess.run(["bash", str(SCRIPT)], capture_output=True, text=True, timeout=30,
                           env={"HOME": str(self.home), "PATH": "/usr/bin:/bin", "FRAMETOP_CONF": str(self.conf)})
        self.assertEqual(r.returncode, 0, r.stderr)
        return r.stdout.splitlines(), r.stderr

    def test_frametops_engine_is_a_plain_install(self):
        self.backbone(self.home / DEFAULT)
        for conf in (None, "", "HANDS_ENGINE=frametop\n", "HANDS_MODE=frametop\n", "HANDS_ENGINE=\n",
                     "HANDS_ENGINE=quest\nHANDS_ENGINE=frametop\n"):
            with self.subTest(conf=conf):
                self.assertEqual(self.run_with(conf), ([], ""))

    def test_quest_in_the_default_folder(self):
        folder = self.backbone(self.home / DEFAULT)
        for conf in ("HANDS_ENGINE=quest\n", "HANDS_ENGINE=quest\nHANDS_QUEST=\n",
                     "HANDS_ENGINE=quest   # the Quest model\n", "HANDS_ENGINE=frametop\nHANDS_ENGINE=quest\n"):
            with self.subTest(conf=conf):
                self.assertEqual(self.run_with(conf), (["--quest", str(folder)], ""))

    def test_quest_in_a_folder_of_its_own(self):
        folder = self.backbone(self.home / "models" / "my quest")
        for given in (str(folder), "~/models/my quest", f'"{folder}"', "'~/models/my quest'  # mine"):
            with self.subTest(given=given):
                self.assertEqual(self.run_with(f"HANDS_ENGINE=quest\nHANDS_QUEST={given}\n"),
                                 (["--quest", str(folder)], ""))

    def test_quest_without_its_backbone_says_why(self):
        (self.home / DEFAULT).mkdir(parents=True)
        out, err = self.run_with("HANDS_ENGINE=quest\n")
        self.assertEqual(out, [])
        self.assertIn("no quest_backbone.npz", err)
        out, err = self.run_with("HANDS_ENGINE=quest\nHANDS_QUEST=models/quest\n")
        self.assertEqual(out, [])
        self.assertIn("isn't a full path", err)


if __name__ == "__main__":
    unittest.main()
