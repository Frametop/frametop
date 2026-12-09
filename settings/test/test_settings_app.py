"""Frametop Settings (settings/), offline: the window loads, every section opens its page without QML
warnings, an area's backend is made only when one of its sections opens, the search finds
sections by their words and the text on their pages and marks them on the page showing, and the section to start on comes from the argument or FT_SETTINGS_PAGE.
HOME is a temp folder, and every command for the host is a fake: nothing is read from or sent to
the host, ft-screens or the relay. Needs PySide6 and Kirigami (the image's python3).

  python3 settings/test/test_settings_app.py
"""
import os
import re
import sys
import tempfile
import time
import unittest
from pathlib import Path

os.environ["HOME"] = tempfile.mkdtemp(prefix="ft-settings-test-")
os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "settings"))
import ft_settings  # noqa: E402
from PySide6.QtCore import QObject, QPointF  # noqa: E402
from PySide6.QtGui import QGuiApplication  # noqa: E402
from PySide6.QtQml import QQmlApplicationEngine  # noqa: E402

HOST_CMDS = []


def fake_host_command(*cmd):
    """Every area's host commands: noted, and run as `true` (nothing reaches the host)."""
    HOST_CMDS.append(cmd)
    return ["true"]


def patched_backend(area):
    module = ft_settings.AREAS[area][1]
    folder = str(ROOT / ft_settings.AREAS[area][0])
    if folder not in sys.path:
        sys.path.insert(0, folder)
    mod = __import__(module)
    if hasattr(mod, "host_command"):
        mod.host_command = fake_host_command
    if hasattr(mod, "tool_command"):  # Frametop's own programs (ft-handview, ft-model-import)
        mod.tool_command = fake_host_command
    if hasattr(mod, "host"):  # input-settings' own runner
        mod.host = lambda *cmd, timeout=20: (HOST_CMDS.append(cmd), _Done())[1]
    b = mod.Backend()
    if hasattr(b, "_send"):  # the relay, the pointer helper, the gaze service: never asked
        b._send = lambda *a, **k: False
    return b


class _Done:
    returncode, stdout, stderr = 1, "", "fake"


class Window:
    """The app's window in an engine of its own, with the warnings it printed."""

    def __init__(self, test, start="screens", kind="screens"):
        self.app = QGuiApplication.instance() or QGuiApplication([])
        self.made = []
        old = ft_settings.make_backend
        ft_settings.make_backend = lambda area: (self.made.append(area), patched_backend(area))[1]
        test.addCleanup(setattr, ft_settings, "make_backend", old)
        self.settings = ft_settings.Settings(start=start, kind=kind)
        self.engine = QQmlApplicationEngine()
        self.warnings = []
        self.engine.warnings.connect(lambda ws: self.warnings.extend(w.toString() for w in ws))
        if not ft_settings.load(self.engine, self.settings):
            test.skipTest("main.qml didn't load here (no Kirigami?): " + "; ".join(self.warnings[:3]))
        self.root = self.engine.rootObjects()[0]
        self.spin()

    def spin(self, seconds=0.2):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            self.app.processEvents()
            time.sleep(0.01)

    def show(self, name):
        self.root.showSection(name)
        self.spin()

    def page_title(self):
        return self.root.property("pageTitle")

    def own_warnings(self):
        """Ours: not the "not placed in the graphics scene" ones Qt prints for offscreen popups."""
        return [w for w in self.warnings if "not placed in the graphics scene" not in w]


class App(unittest.TestCase):
    def test_every_section_opens_its_page(self):
        w = Window(self)
        for name, area, group, title, icon, words in ft_settings.SECTIONS:
            with self.subTest(section=name):
                w.show(name)
                self.assertEqual(w.root.property("current"), name)
                self.assertEqual(w.page_title(), title)
        self.assertEqual(w.own_warnings(), [])
        self.assertEqual(sorted(set(w.made)), sorted(ft_settings.AREAS))
        self.assertEqual(len(w.made), len(ft_settings.AREAS), "each backend is made once")

    def test_backends_are_made_when_their_page_opens(self):
        w = Window(self, start="remote-access")
        self.assertEqual(w.made, ["access"])
        self.assertEqual(w.page_title(), "Remote access")
        w.show("pointer")
        self.assertEqual(w.made, ["access", "input"])
        self.assertEqual(w.own_warnings(), [])

    def test_gamescope_has_no_visibility_page(self):
        w = Window(self, kind="gamescope")
        names = [s["name"] for s in w.settings.sections]
        for name in ft_settings.SCREENS_ONLY:   # ft-screens' pages
            self.assertNotIn(name, names)
        self.assertIn("screens", names)

    def test_no_page_is_wider_than_the_window(self):
        # A switch or a line of help with long text makes its form wider than the page: the form's
        # labels then stack over their controls and the text is cut off at the window's edge. Long
        # text goes in a Hint (settings/controls) under a short label.
        w = Window(self)
        right = w.root.contentItem().width()

        def shown(item):
            if not item.isVisible():
                return
            yield item
            for child in item.childItems():
                yield from shown(child)

        for name, area, group, title, icon, words in ft_settings.SECTIONS:
            with self.subTest(section=name):
                w.show(name)
                w.spin(0.3)
                wide = sorted({str(item.property("text"))[:60] for item in shown(w.root.contentItem())
                               if item.property("text") and item.width() > 0
                               and item.mapToScene(QPointF(item.width(), 0)).x() > right + 1})
                self.assertEqual(wide, [], "text past the window's right edge")

    def test_search(self):
        w = Window(self)
        search = w.root.findChild(QObject, "search")
        sections = w.root.findChild(QObject, "sections")
        self.assertIsNotNone(search)
        self.assertEqual(sections.property("count"), len(ft_settings.SECTIONS))
        for text, expect in (("vnc", ["remote-access"]), ("moonlight", ["remote-displays"]),
                             ("EYE calibrate", ["gaze"]), ("vrm", ["appearance"]), ("zzz", [])):
            with self.subTest(text=text):
                search.setProperty("text", text)
                w.spin(0.05)
                found = [s["name"] for s in sections.property("model")]
                self.assertEqual(found, expect)
        # The words on a page find it too, with the line they're on under its title; a plural finds
        # the singular (user, 2026-12-09: "if the setting text contains steam anywhere, searching
        # steam would filter the left bar").
        for text, expect in (("steam", ["visibility", "steam", "power"]), ("align steam bar", ["visibility"]),
                             ("grab paddings", ["handles"])):
            with self.subTest(text=text):
                search.setProperty("text", text)
                w.spin(0.05)
                found = [s["name"] for s in sections.property("model")]
                for name in expect:
                    self.assertIn(name, found)
                self.assertNotIn("remote-access", found)
                if text == "steam":   # only in their status lines and closed groups (user: "not search hidden text")
                    for name in ("ignore", "bluetooth", "gaze", "layout"):
                        self.assertNotIn(name, found)
        search.setProperty("text", "align steam bar")
        w.spin(0.05)
        self.assertEqual([(s["name"], s["hit"]) for s in sections.property("model")],
                         [("visibility", "Align with Steam bar")])
        def items(item):  # a view's delegates are its content's child items, not QObject children
            for c in item.childItems():
                yield c
                yield from items(c)
        hits = [o.property("text") for o in items(sections.property("contentItem")) if o.objectName() == "hit"]
        self.assertIn("Align with Steam bar", hits)
        search.setProperty("text", "vnc")  # found by its title's words: no line under it
        w.spin(0.05)
        self.assertEqual([s["hit"] for s in sections.property("model")], [""])
        # Typing only filters: no page opens until Enter (one would take the keyboard mid-word).
        search.setProperty("text", "gaz")
        w.spin(0.6)
        self.assertEqual(w.root.property("current"), "screens")
        search.setProperty("text", "")

    def test_search_marks_the_page(self):
        """The words searched for are marked on the page showing, with lines on its scroll bar, and
        nothing scrolls or opens (user, 2026-12-09: "it shouldn't navigate")."""
        w = Window(self, start="visibility")
        search = w.root.findChild(QObject, "search")
        hl = w.root.findChild(QObject, "highlight")
        y0 = hl.property("scrolled")
        search.setProperty("text", "steam")
        w.spin(0.4)
        self.assertGreater(hl.property("count"), 3)
        self.assertGreater(hl.property("markCount"), 0)
        self.assertEqual(hl.property("scrolled"), y0)
        self.assertEqual(w.root.property("current"), "visibility")
        # Another page: its own marks, the last page's gone without a warning (the boxes went
        # with the page: user, 2026-12-09, the scroll bar's lines didn't change with the page).
        marks = hl.property("markCount")
        w.show("power")
        w.spin(0.4)
        self.assertGreater(hl.property("count"), 0)
        self.assertNotEqual(hl.property("markCount"), marks)
        w.show("visibility")
        w.spin(2.3)   # past a re-read on its timer
        self.assertEqual(hl.property("markCount"), marks)
        self.assertEqual(w.own_warnings(), [])
        search.setProperty("text", "zzzq")
        w.spin(0.4)
        self.assertEqual((hl.property("count"), hl.property("markCount")), (0, 0))
        search.setProperty("text", "")
        w.spin(0.4)
        self.assertEqual(hl.property("count"), 0)
        self.assertEqual(w.own_warnings(), [])

    def test_page_text(self):
        """Each page's words come from its QML: its labels and hints, not its keys, ids or icons."""
        for name, area, *_ in ft_settings.SECTIONS:
            folder, _, pages = ft_settings.AREAS[area]
            text = ft_settings.page_text(folder, pages, name)
            with self.subTest(section=name):
                self.assertGreater(len(text), 5)
                self.assertEqual(len(text), len(set(text)))
                for t in text:
                    self.assertNotRegex(t, r"^[a-z0-9_.:/-]+$|^[A-Z0-9_]+$")
        vis = ft_settings.page_text("display-settings", "DisplayPages.qml", "visibility")
        self.assertIn("Align with Steam bar:", vis)
        self.assertNotIn("DASH_TILE_AT_BAR", vis)
        # Text that doesn't show as the page opens isn't its text: a status line, an error, help
        # behind More, a closed group's rows, a tooltip, a drop-down's other choices.
        ctl = ft_settings.page_text("input-settings", "InputPages.qml", "controllers")
        self.assertFalse([t for t in ctl if "isn't responding" in t or "Couldn't register" in t])
        self.assertNotIn("Loading active SteamVR overlays…", ft_settings.page_text("input-settings", "InputPages.qml", "ignore"))
        scr = ft_settings.page_text("display-settings", "DisplayPages.qml", "screens")
        self.assertFalse([t for t in scr if "Save your setup anytime" in t])          # the help footer
        self.assertFalse([t for t in scr if "Restart the desktop to apply" in t])     # a message
        self.assertIn("Resolution:", scr)
        hd = ft_settings.page_text("display-settings", "DisplayPages.qml", "handles")
        self.assertNotIn("SteamOS style (gray to white)", hd)   # a drop-down's choice
        # A page in a file of its own (HandlesPage.qml) brings its words.
        self.assertIn("Grab bars", ft_settings.page_text("display-settings", "DisplayPages.qml", "handles"))

    def test_start_section(self):
        self.assertEqual(ft_settings.start_section(["pointer"], {}), "pointer")
        self.assertEqual(ft_settings.start_section([], {"FT_SETTINGS_PAGE": "gaze"}), "gaze")
        self.assertEqual(ft_settings.start_section(["nope"], {"FT_SETTINGS_PAGE": "power"}), "power")
        self.assertEqual(ft_settings.start_section([], {}), ft_settings.NAMES[0])

    def test_sections_are_named_once_and_each_area_has_its_pages(self):
        self.assertEqual(len(ft_settings.NAMES), len(set(ft_settings.NAMES)))
        for area, (folder, module, qml) in ft_settings.AREAS.items():
            text = (ROOT / folder / qml).read_text()
            self.assertTrue((ROOT / folder / (module + ".py")).is_file(), module)
            self.assertIn("function page(name)", text, qml)
            for name, a, *_ in ft_settings.SECTIONS:
                if a == area:
                    self.assertTrue(re.search(rf'(\b{re.escape(name)}\b\s*:|"{re.escape(name)}")', text),
                                    f"{qml} has no page for {name}")


if __name__ == "__main__":
    unittest.main()
