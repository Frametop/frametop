"""Tests for hands/handsvrgames.py (HANDS_VR_GAMES setting and driver_fht status)."""
import json
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "hands"))
import handsvrgames as hvg  # noqa: E402


class HandsVrGamesTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.home = Path(self.tmp.name)
        self.conf = self.home / "frametop.conf"
        self.conf.write_text("# test\nHANDS_MODEL=leeroy-exp\n", encoding="utf-8")

    def tearDown(self):
        self.tmp.cleanup()

    def _install_driver(self, register=True):
        so = self.home / hvg.DRIVER_SO_REL
        so.parent.mkdir(parents=True, exist_ok=True)
        so.write_bytes(b"ELF")
        if register:
            vrpath = self.home / hvg.VRPATH_REL
            vrpath.parent.mkdir(parents=True, exist_ok=True)
            vrpath.write_text(
                json.dumps({"external_drivers": [str(self.home / hvg.DRIVER_REL)]}),
                encoding="utf-8",
            )

    def test_off_and_uninstalled_by_default(self):
        st = hvg.state(conf_path=str(self.conf), home=str(self.home))
        self.assertEqual((st["on"], st["model_ok"], st["installed"], st["registered"], st["ready"]),
                         (False, True, False, False, False))
        self.assertIn("install.sh", st["note"])

    def test_requires_leeroy_exp_model(self):
        self._install_driver(register=True)
        st = hvg.state({"HANDS_MODEL": "latest", "HANDS_VR_GAMES": "1"}, home=str(self.home))
        self.assertTrue(st["on"])
        self.assertFalse(st["model_ok"])
        self.assertTrue(st["ready"])
        self.assertIn("Leeroy's experimental", st["note"])

    def test_ready_and_cli_toggle(self):
        self._install_driver(register=True)
        self.assertEqual(hvg.main(["on"], conf_path=str(self.conf), home=str(self.home)), 0)
        st = hvg.state(conf_path=str(self.conf), home=str(self.home))
        self.assertEqual((st["on"], st["model_ok"], st["ready"]), (True, True, True))
        self.assertIn("31-bone", st["note"])
        self.assertEqual(hvg.main(["off"], conf_path=str(self.conf), home=str(self.home)), 0)
        self.assertFalse(hvg.state(conf_path=str(self.conf), home=str(self.home))["on"])
        self.assertIn("# test", self.conf.read_text(encoding="utf-8"))

    def test_installed_but_unregistered(self):
        self._install_driver(register=False)
        st = hvg.state(conf_path=str(self.conf), home=str(self.home))
        self.assertTrue(st["installed"])
        self.assertFalse(st["registered"])
        self.assertFalse(st["ready"])


if __name__ == "__main__":
    unittest.main()
