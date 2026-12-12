"""Frametop Settings' rules file (~/.config/frametop-input.json): one that doesn't
read is kept, with a .bad- copy, and never saved over; read_json gives {} for it, and before,
the next change saved that {} over everything in it. HOME is a temporary directory; nothing
goes to the host. Needs PySide6 (the image's python3).
Run: python3 input-settings/test/test_rules_file.py"""
import json
import os
import sys
import tempfile
import unittest
from pathlib import Path

HOME = tempfile.mkdtemp()
os.environ["HOME"] = HOME
os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "input-settings"))
import ft_input_settings as fis  # noqa: E402
from PySide6.QtGui import QGuiApplication  # noqa: E402


class Done:
    returncode, stdout, stderr = 1, "", ""


fis.host = lambda *cmd, timeout=20: Done()


class RulesFile(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QGuiApplication.instance() or QGuiApplication([])
        cls.b = fis.Backend()
        cls.sent = []
        cls.b._send = lambda text, to=fis.RELAY: cls.sent.append(text) or True
        cls.said = []
        cls.b.message.connect(lambda text, error: cls.said.append((text, error)))

    def setUp(self):
        self.tmp = tempfile.mkdtemp(dir=HOME)
        fis.RULES_PATH = os.path.join(self.tmp, "frametop-input.json")
        self.path = Path(fis.RULES_PATH)
        self.said.clear()
        self.sent.clear()

    def backups(self):
        return [n for n in os.listdir(self.tmp) if n.startswith("frametop-input.json.bad-")]

    def check_kept(self, text):
        self.path.write_text(text)
        self.b.setRole("dev1", "pointer", "Mouse")
        self.b._set_rule("pause_auto", False, "Pause: off")
        self.assertEqual(self.path.read_text(), text)  # not saved over
        self.assertEqual(len(self.backups()), 1)       # one copy, however often it's tried
        self.assertEqual((Path(self.tmp) / self.backups()[0]).read_text(), text)
        self.assertTrue(self.said and all(error for _, error in self.said), self.said)  # no "saved" after it
        self.assertIn("won't save over it", self.said[0][0])
        self.assertEqual(self.sent, [])  # the relay isn't told to reload

    def test_bad_json_is_kept(self):
        self.check_kept('{"devices": {"dev0": {"role": "keyboard"}},}')

    def test_top_level_list_is_kept(self):
        self.check_kept('[{"devices": {}}]')

    def test_a_good_file_saves_and_keeps_the_rest(self):
        self.path.write_text(json.dumps({"key_bindings": {"125": "screens_toggle"}, "pause_auto": True}))
        self.b.setRole("dev1", "pointer", "Mouse")
        saved = json.loads(self.path.read_text())
        self.assertEqual(saved["devices"], {"dev1": {"role": "pointer", "name": "Mouse"}})
        self.assertEqual(saved["key_bindings"], {"125": "screens_toggle"})
        self.assertEqual(self.said, [("Mouse: " + fis.ROLE_LABELS["pointer"], False)])
        self.assertEqual(self.sent, ["reload"])
        self.assertEqual(sorted(os.listdir(self.tmp)), [".frametop-input.json.lock", "frametop-input.json"])

    def test_keyboard_alt_meta_swap_is_keyboard_with_the_swap(self):
        self.path.write_text(json.dumps({"devices": {"kb": {"role": "passthrough", "name": "TK"}}}))
        self.b.setRole("kb", "passthrough_swap", "TK")
        self.assertEqual(json.loads(self.path.read_text())["devices"],
                         {"kb": {"role": "passthrough", "name": "TK", "swap_alt_meta": True}})
        self.b._nodes = [{"id": "kb", "name": "TK", "bus": "bluetooth", "kinds": ["keyboard"],
                          "path": "/dev/input/event7", "role": "passthrough", "grabbed": False}]
        self.assertEqual(self.b.devices[0]["role"], "passthrough_swap")    # what the box shows
        self.b.setRole("kb", "passthrough", "TK")
        self.assertEqual(json.loads(self.path.read_text())["devices"], {"kb": {"role": "passthrough", "name": "TK"}})
        self.assertEqual(self.b.devices[0]["role"], "passthrough")
        self.b.setRole("kb", "passthrough_swap", "TK")
        self.b.resetRole("kb")
        self.assertEqual(json.loads(self.path.read_text())["devices"], {"kb": {"name": "TK"}})
        self.b._nodes = []

    def test_a_role_change_keeps_the_rest_of_the_devices_rule(self):
        self.path.write_text(json.dumps({"devices": {"kb": {"role": "ignore", "name": "TK", "other": 1}}}))
        self.b.setRole("kb", "pointer", "TK")
        self.assertEqual(json.loads(self.path.read_text())["devices"],
                         {"kb": {"role": "pointer", "name": "TK", "other": 1}})

    def test_no_file_yet(self):
        self.b._set_rule("pause_auto", False, "Pause: off")
        self.assertEqual(json.loads(self.path.read_text()), {"pause_auto": False})
        self.assertEqual(self.said, [("Pause: off", False)])

    def test_meta_tap_switch(self):
        # On by default; off and on again are saved as meta_tap, the rest of the file kept.
        self.path.write_text(json.dumps({"key_bindings": {"125": "steam_menu"}}))
        self.assertTrue(self.b.metaTap)
        self.b.setMetaTap(False)
        self.assertEqual(json.loads(self.path.read_text()), {"key_bindings": {"125": "steam_menu"}, "meta_tap": False})
        self.assertFalse(self.b.metaTap)
        self.b.setMetaTap(True)
        self.assertTrue(json.loads(self.path.read_text())["meta_tap"])
        self.assertEqual(self.sent, ["reload", "reload"])

    def test_carry_on_float_switch(self):
        # Off by default (DEE-328's audit); on and off again are saved as carry_on_float.
        self.path.write_text(json.dumps({"meta_tap": False}))
        self.assertFalse(self.b.carryOnFloat)
        self.b.setCarryOnFloat(True)
        self.assertEqual(json.loads(self.path.read_text()), {"meta_tap": False, "carry_on_float": True})
        self.assertTrue(self.b.carryOnFloat)
        self.b.setCarryOnFloat(False)
        self.assertFalse(json.loads(self.path.read_text())["carry_on_float"])
        self.assertFalse(self.b.carryOnFloat)

    def test_fixed_file_saves_again(self):
        self.path.write_text("not json")
        self.b.setRole("dev1", "pointer", "Mouse")
        self.path.write_text("{}")
        self.b.setRole("dev1", "pointer", "Mouse")
        self.assertEqual(json.loads(self.path.read_text())["devices"]["dev1"]["role"], "pointer")


    def test_keys_action_on_a_controller_button(self):
        # "keys:CODES" (the relay taps that combination): saved and named, a bad one isn't saved.
        self.b.setControllerMapping("right/b", "keys:125+32")
        self.b.setControllerMapping("right/a", "keys:125+d")
        self.assertEqual(json.loads(self.path.read_text())["controller_buttons"], {"right/b": "keys:125+32"})
        self.assertEqual([m["actionLabel"] for m in self.b.controllerMappings], ["Press Meta+D"])
        self.assertEqual(fis.action_label("keys:29+42+1"), "Press Ctrl+Shift+Esc")
        self.assertTrue(fis.shortcut_mappable("keys:125+32"))
        for bad in ("keys:", "keys:+32", "keys:115", "keys:116", "keys:0", "keys:256", "keys:1+2+3+4+5+6+7"):
            self.assertFalse(fis.mappable(bad), bad)
        # The Controllers page's dropdown has it, so its row shows the mapping.
        self.assertIn({"value": "keys:125+32", "text": "Press Meta+D"}, self.b.controllerActions)

    def test_each_change_reads_the_file_as_it_is_then(self):
        """A change saved by another program since the window last read the file is kept: each
        edit reads, changes and writes under the file's lock (input_rules.edit_rules)."""
        self.b.setMapping("dev1", 275, "frunner")
        self.path.write_text(json.dumps({**json.loads(self.path.read_text()), "pause_auto": False}))
        self.b.setVrKeyboard("no_keyboard")
        saved = json.loads(self.path.read_text())
        self.assertEqual((saved["pause_auto"], saved["vr_keyboard"]), (False, "no_keyboard"))
        self.assertEqual(saved["buttons"], {"dev1": {"275": "frunner"}})

    def test_what_a_change_found_is_said(self):
        self.path.write_text(json.dumps({"devices": {"dev1": {"name": "Mouse"}},
                                         "buttons": {"dev1": {"275": "frunner", "276": "none"}}}))
        self.b.clearMappings("dev1")
        self.b.forgetDevice("dev1")
        self.assertEqual(self.said, [("Removed 2 bindings; defaults restored", False), ("Forgot Mouse", False)])
        self.assertEqual(json.loads(self.path.read_text()), {"devices": {}, "buttons": {}})

    def test_removing_a_command_nothing_ran_leaves_the_file(self):
        """Nothing to drop: the rules file isn't locked or read strictly, so one that doesn't
        read doesn't stop the "removed" message."""
        self.path.write_text("not json")
        real, fis.ft_commands.remove = fis.ft_commands.remove, lambda name: None
        try:
            self.b.removeCommand("x")
        finally:
            fis.ft_commands.remove = real
        self.assertEqual(self.said, [("x removed", False)])
        self.assertEqual(sorted(os.listdir(self.tmp)), ["frametop-input.json"])

    def test_dictation_without_keys_writes_nothing(self):
        self.path.write_text('{"key_bindings": {"125": "screens_toggle"}}')
        self.b.setDictationKeyMode("dictate_hold")
        self.assertEqual(self.path.read_text(), '{"key_bindings": {"125": "screens_toggle"}}')
        self.assertEqual(self.said, [("Dictation has no keys: add one on the Keyboard & shortcuts page", True)])
        self.assertEqual(self.sent, [])


if __name__ == "__main__":
    unittest.main()
