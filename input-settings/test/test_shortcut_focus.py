"""Frametop Settings' App shortcuts page (shortcut_focus.py, AppShortcutsPage.qml), offline: which apps
and computers it lists, and each switch as it lands in the rules file. Then the page itself in Frametop
Settings: it opens without QML warnings, and its switches work. Needs PySide6 (the page's test: Kirigami
too; the image's python3).
Run: python3 input-settings/test/test_shortcut_focus.py"""
import json
import os
import re
import sys
import tempfile
import time
import unittest
from pathlib import Path

os.environ["HOME"] = tempfile.mkdtemp()
os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "input-settings"))
sys.path.insert(0, str(ROOT / "settings"))
import ft_input_settings as fis  # noqa: E402
import ft_settings  # noqa: E402  (Frametop Settings, the window the page is in)
import shortcut_focus  # noqa: E402
from PySide6.QtCore import QMetaObject, QPointF  # noqa: E402
from PySide6.QtGui import QGuiApplication  # noqa: E402
from PySide6.QtQml import QQmlApplicationEngine  # noqa: E402

fis.Backend._send = lambda self, text, to=fis.RELAY: True   # (nothing reaches a relay running here)

ENTRIES = {
    "helio": "[Desktop Entry]\nType=Application\nName=Helio Glass\nX-Frametop-Shortcuts=app\n[Desktop Action x]\nName=Other\n",
    "kate": "[Desktop Entry]\nType=Application\nName=Kate\n",
    "helper": "[Desktop Entry]\nType=Application\nName=Helper\nNoDisplay=true\n",
    "link": "[Desktop Entry]\nType=Link\nName=Link\n",
}
LAYOUT = {"hosts": [{"name": "dody", "address": "192.0.2.7", "displays": []}, {"name": "mac", "address": "192.0.2.8"}]}


def write_files():
    """The installed apps, the layout and empty rules, in the temp HOME."""
    apps = Path(os.environ["HOME"]) / "apps"
    apps.mkdir(exist_ok=True)
    for name, text in ENTRIES.items():
        (apps / f"{name}.desktop").write_text(text)
    for path, data in ((fis.RULES_PATH, {"key_bindings": {"125+57": "frunner"}}), (fis.LAYOUT_PATH, LAYOUT)):
        os.makedirs(os.path.dirname(path), exist_ok=True)
        Path(path).write_text(json.dumps(data))
    shortcut_focus.app_dirs = lambda: [str(apps)]


def backend():
    b = fis.Backend()
    b.notifier.setEnabled(False)
    b.shortcutFocus._dirs = shortcut_focus.app_dirs
    b.shortcutFocus.opened()
    return b


def rules():
    return json.loads(Path(fis.RULES_PATH).read_text())


class Lists(unittest.TestCase):
    def setUp(self):
        write_files()
        self.apps = shortcut_focus.installed(shortcut_focus.app_dirs())

    def test_the_apps_that_ask_and_the_ones_switched(self):
        self.assertEqual([(r["key"], r["on"], r["mine"]) for r in shortcut_focus.app_rows({}, self.apps)], [("helio", True, False)])
        mine = {"shortcut_focus": {"apps": {"helio": False, "kate": True, "gone.app": True, "bad": 3}}}
        self.assertEqual([(r["name"], r["on"]) for r in shortcut_focus.app_rows(mine, self.apps)],
                         [("gone.app", True), ("Helio Glass", False), ("Kate", True)])

    def test_the_apps_that_can_be_added(self):
        self.assertEqual([r["key"] for r in shortcut_focus.other_apps({}, self.apps)], ["kate"])

    def test_the_first_folder_with_a_name_wins(self):
        other = tempfile.mkdtemp()
        (Path(other) / "kate.desktop").write_text(ENTRIES["kate"].replace("Name=Kate", "Name=Mine"))
        self.assertEqual(shortcut_focus.installed([other, "/nowhere", *shortcut_focus.app_dirs()])["kate"]["name"], "Mine")

    def test_the_computers(self):
        self.assertEqual([(r["name"], r["on"]) for r in shortcut_focus.computer_rows(
            {"shortcut_focus": {"computers": {"mac": False, "gone": False}}}, LAYOUT)], [("dody", True), ("mac", False)])


class Backend(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QGuiApplication.instance() or QGuiApplication([])

    def setUp(self):
        write_files()
        self.b = backend()
        self.focus = self.b.shortcutFocus
        self.said = []
        self.b.message.connect(lambda text, error: self.said.append((text, error)))

    def test_switches_are_saved_beside_the_rest(self):
        self.focus.setApp("helio", "Helio Glass", False)
        self.focus.setComputer("dody", False)
        self.focus.setApp("kate", "Kate", True)
        self.assertEqual(rules(), {"key_bindings": {"125+57": "frunner"},
                                   "shortcut_focus": {"apps": {"helio": False, "kate": True}, "computers": {"dody": False}}})
        self.assertEqual([(r["key"], r["on"]) for r in self.focus.apps], [("helio", False), ("kate", True)])
        self.assertEqual(self.focus.others, [])
        self.focus.removeApp("kate", "Kate")
        self.assertEqual(rules()["shortcut_focus"]["apps"], {"helio": False})
        self.assertEqual([r["key"] for r in self.focus.others], ["kate"])
        self.assertEqual([error for _, error in self.said], [False] * 4)

    def test_a_switch_in_a_bar_menu_shows_here(self):
        seen = []
        self.focus.changed.connect(lambda: seen.append(1))
        self.focus.refresh()
        self.assertEqual(seen, [], "nothing changed")
        Path(fis.RULES_PATH).write_text(json.dumps({"shortcut_focus": {"computers": {"mac": False}}}))
        self.focus.refresh()
        self.assertEqual((seen, [r["on"] for r in self.focus.computers]), ([1], [True, False]))

    def test_a_rules_file_that_doesnt_read_is_kept(self):
        Path(fis.RULES_PATH).write_text("{broken")
        self.focus.setComputer("dody", False)
        self.assertEqual(Path(fis.RULES_PATH).read_text(), "{broken")
        self.assertTrue(self.said[-1][1])
        self.assertTrue(self.focus.computers[0]["on"])


class Page(unittest.TestCase):
    def test_everything_the_page_asks_its_object_for_is_there(self):
        qml = (ROOT / "input-settings" / "AppShortcutsPage.qml").read_text()
        asked = set(re.findall(r"\b(?:page\.)?focused\.(\w+)", qml))
        self.assertGreaterEqual(asked, {"apps", "computers", "others", "setApp", "setComputer", "removeApp"})
        self.assertEqual(sorted(n for n in asked if not hasattr(shortcut_focus.ShortcutFocus, n)), [])

    def test_it_opens_and_its_switches_work(self):
        app = QGuiApplication.instance() or QGuiApplication([])
        write_files()
        b = backend()
        errors = []
        engine = QQmlApplicationEngine()
        engine.warnings.connect(lambda ws: errors.extend(w.toString() for w in ws))
        settings = ft_settings.Settings(start="app-shortcuts", backends={"input": b})
        ft_settings.load(engine, settings)
        self.kept = engine, settings
        if not engine.rootObjects():
            self.skipTest("Frametop Settings didn't load here (no Kirigami?): " + "; ".join(errors[:3]))
        root = engine.rootObjects()[0]

        def settle():
            deadline = time.monotonic() + 0.5
            while time.monotonic() < deadline:
                app.processEvents()
                time.sleep(0.01)

        def find(name):
            return next((o for o in items(root) if o.objectName() == name), None)

        def items(top):
            """The objects in the window: a Repeater's delegates are only its visual children."""
            seen, todo = set(), [top]
            while todo:
                o = todo.pop()
                if o is None or o in seen:
                    continue
                seen.add(o)
                yield o
                todo += o.children() + (o.childItems() if hasattr(o, "childItems") else [])

        def in_order(*names):
            """Down the page: a row made again by its switch stays where it was (it went under "Add an app")."""
            at = [find(n).mapToScene(QPointF(0, 0)).y() for n in names]
            self.assertEqual(at, sorted(set(at)), names)
        settle()
        self.assertIsNotNone(find("appShortcutsIntro"), "the App shortcuts page didn't open")
        self.assertFalse(find("shortcutsNoComputers").property("visible"))
        for name, table, key in (("shortcutsComputer_dody", "computers", "dody"), ("shortcutsApp_helio", "apps", "helio")):
            switch = find(name)
            self.assertIsNotNone(switch, name)
            self.assertTrue(switch.property("checked"))
            QMetaObject.invokeMethod(switch, "toggle")
            QMetaObject.invokeMethod(switch, "toggled")
            settle()
            self.assertIs(rules()["shortcut_focus"][table][key], False)
            self.assertFalse(find(name).property("checked"))
            in_order("appShortcutsIntro", "shortcutsComputer_dody", "shortcutsComputer_mac", "shortcutsApp_helio", "shortcutsAdd")
        QMetaObject.invokeMethod(find("shortcutsAdd"), "clicked")
        settle()
        self.assertIs(rules()["shortcut_focus"]["apps"]["kate"], True)
        self.assertIsNotNone(find("shortcutsApp_kate"), "the app added is listed")
        in_order("shortcutsComputer_mac", "shortcutsApp_helio", "shortcutsApp_kate", "shortcutsAdd")
        self.assertEqual([e for e in errors if "AppShortcutsPage.qml" in e], [])


if __name__ == "__main__":
    unittest.main()
