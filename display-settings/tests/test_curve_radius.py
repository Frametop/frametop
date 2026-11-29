"""Display Settings' curve radius set by hand, a screen's own (the layout's "curve_radius",
ft-screens' curveset): kept, clamped, sent live, and the curve ft-screens answers with kept too.
HOME is a temp folder and the ask to ft-screens is recorded, not sent. Needs PySide6 (the image's
python3).

  python3 display-settings/tests/test_curve_radius.py
"""
import os
import sys
import tempfile
import unittest
from pathlib import Path

os.environ["HOME"] = tempfile.mkdtemp(prefix="ft-display-settings-curve-")
os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ft_display_settings as fds  # noqa: E402
from PySide6.QtGui import QGuiApplication  # noqa: E402

L = fds.ft_layout


class CurveRadius(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QGuiApplication.instance() or QGuiApplication([])

    def setUp(self):
        old = L.backend
        L.backend = lambda: "screens"
        self.addCleanup(setattr, L, "backend", old)
        layout = L.load_layout()
        layout["screens"] = [{"size": [1920, 1080], "metres": 2.0, "curve": 1.8}, {"size": [1920, 1080], "metres": 2.0}]
        L.save_layout(layout)
        self.b = fds.Backend()
        self.b._running, self.b._running_count = True, 2
        self.asked, self.reply = [], "ok 1.800 0.000"
        self.b._ask_screens = lambda text, then=None: (self.asked.append(text), then and then(self.reply))
        self.changes = []
        self.b.changed.connect(lambda: self.changes.append(1))

    def screen(self, i):
        return L.load_layout()["screens"][i]

    def test_set_sent_and_kept_with_the_curve_it_gives(self):
        self.reply = "ok 1.250 1.250"
        self.b.setCurveRadius(0, 1.25)
        self.assertEqual(self.asked, ["curveset 1 1.250"])
        self.assertEqual((self.screen(0)["curve_radius"], self.screen(0)["curve"]), (1.25, 1.25))
        self.assertEqual(self.b.screenList[0]["curveRadius"], 1.25)
        self.assertEqual(len(self.changes), 1)   # automatic -> set by hand: the cards again

    def test_the_sliders_steps_dont_remake_the_cards(self):
        self.b.setCurveRadius(0, 1.25)
        self.changes.clear()
        for r in (1.3, 1.35, 1.4):
            self.b.setCurveRadius(0, r)
        self.assertEqual((self.changes, self.screen(0)["curve_radius"]), ([], 1.4))

    def test_a_flat_screen_stays_flat(self):
        self.reply = "ok 0.000 0.800"
        self.b.setCurveRadius(1, 0.8)
        self.assertEqual((self.screen(1)["curve_radius"], self.screen(1)["curve"]), (0.8, 0.0))

    def test_automatic_again(self):
        self.b.setCurveRadius(0, 1.25)
        self.reply = "ok 2.100 0.000"   # (ft-screens: its distance from the head now)
        self.b.setCurveRadius(0, 0)
        self.assertEqual(self.asked[-1], "curveset 1 0.000")
        self.assertEqual((self.screen(0)["curve_radius"], self.screen(0)["curve"]), (0.0, 2.1))
        self.assertEqual(self.b.screenList[0]["curveRadius"], 0)

    def test_clamped(self):
        self.b.setCurveRadius(0, 0.01)
        self.b.setCurveRadius(0, 500)
        self.assertEqual(self.asked, ["curveset 1 0.250", "curveset 1 20.000"])

    def test_desktop_not_running_only_kept(self):
        self.b._running = False
        self.b.setCurveRadius(0, 1.5)
        self.assertEqual(self.asked, [])
        self.assertEqual((self.screen(0)["curve_radius"], self.screen(0)["curve"]), (1.5, 1.5))   # (curved: at it)
        self.b.setCurved(1, True)   # the other, curved while it's off: at the layout's distance
        self.assertEqual(self.screen(1)["curve"], float(L.load_layout()["preset"]["distance"]))
        self.b.setCurveRadius(1, 0.9)
        self.b.setCurved(1, False)
        self.b.setCurved(1, True)   # ...and at the radius set by hand once there is one
        self.assertEqual(self.screen(1)["curve"], 0.9)

    def test_the_page_has_the_control(self):
        text = (Path(fds.HERE) / "DisplayPages.qml").read_text()
        self.assertIn("backend.setCurveRadius(card.modelData.index, value)", text)
        self.assertIn("backend.setCurveRadius(card.modelData.index, checked ? ownRadius.value : 0)", text)

    def test_the_screens_page_loads_with_it(self):
        from test_grab_bar import page_errors
        self.b.setCurveRadius(0, 1.5)   # (one screen's own, one automatic: both states of the row)
        errors = page_errors(self.b, "screens", "DisplayPages.qml")
        if errors is None:
            self.skipTest("Frametop Settings didn't load here (no Kirigami?)")
        lines = (Path(fds.HERE) / "DisplayPages.qml").read_text().split("\n")
        first = next(i for i, t in enumerate(lines) if 'label: "Curve radius:"' in t) - 2
        last = next(i for i in range(first, len(lines)) if "Automatic: your distance" in lines[i]) + 2
        mine = [e for e in errors if any(f"DisplayPages.qml:{n}:" in e for n in range(first, last + 1))]
        self.assertEqual(mine, [])


if __name__ == "__main__":
    unittest.main()
