"""Frametop Settings' Add screen: a 1920x1080 screen more in the layout, up to as many as ft-screens
shows. The layout is a dict here, never the real ~/.config/frametop-layout.json. Needs PySide6
(the image's python3).

  python3 display-settings/tests/test_add_screen.py
"""
import os
import re
import sys
import tempfile
import unittest
from unittest.mock import patch

HERE = os.path.dirname(os.path.abspath(__file__))
os.environ["HOME"] = tempfile.mkdtemp(prefix="ft-display-settings-add-")
os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
sys.path.insert(0, os.path.join(HERE, ".."))
import ft_display_settings as fds  # noqa: E402
from PySide6.QtGui import QGuiApplication  # noqa: E402


class AddScreen(unittest.TestCase):
    def setUp(self):
        QGuiApplication.instance() or QGuiApplication([])
        self.layout, self.saved, self.said = {"screens": [{"size": [2560, 1440]}]}, 0, []
        for name, value in (("load_layout", lambda: self.layout), ("backend", lambda: "screens")):
            p = patch.object(fds.ft_layout, name, value)
            p.start()
            self.addCleanup(p.stop)
        self.b = fds.Backend()
        self.b._save = self.save
        self.b.message.connect(lambda text, error: self.said.append((text, error)))

    def save(self, layout):
        self.saved += 1
        return True

    def test_adds_one(self):
        self.b.addScreen()
        self.assertEqual([s["size"] for s in self.layout["screens"]], [[2560, 1440], [1920, 1080]])
        self.assertEqual((self.saved, self.said), (1, []))

    def test_stops_at_the_most_ft_screens_shows(self):
        for _ in range(140):
            self.b.addScreen()
        self.assertEqual(len(self.layout["screens"]), fds.MAX_SCREENS)
        self.assertEqual(self.saved, fds.MAX_SCREENS - 1)
        self.assertTrue(self.said and all(error for _, error in self.said))

    def test_the_most_is_ft_screens_own(self):
        with open(os.path.join(HERE, "..", "..", "screens", "compositor.c")) as f:
            self.assertEqual(int(re.search(r"#define MAX_SCREENS (\d+)", f.read())[1]), fds.MAX_SCREENS)


if __name__ == "__main__":
    unittest.main()
