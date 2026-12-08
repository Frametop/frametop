"""Frametop Settings' Appearance page itself (avatar/AvatarPages.qml), offline: it loads in the
Settings window with a card for every hand model and for every look, none of them in a list that
has to be opened, and a click on a look's card wears it. ft-handview is a made-up program
(test_appearance.py's FAKE), HOME and the settings file are temporary, and nothing is sent to the
real ft-handview. Needs PySide6 and Kirigami (the image's python3).

  python3 avatar/tests/test_appearance_page.py
"""
import os
import struct
import sys
import tempfile
import time
import unittest
import zlib
from pathlib import Path

HOME = tempfile.mkdtemp()
os.environ["HOME"] = HOME
os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(HERE.parent))
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(ROOT / "settings"))
import hand_models  # noqa: E402

try:
    from PySide6.QtCore import Q_ARG, Q_RETURN_ARG, QCoreApplication, QEvent, QMetaObject, QObject, QPointF, Qt
    from PySide6.QtGui import QGuiApplication, QMouseEvent
    from PySide6.QtQml import QQmlApplicationEngine
    from PySide6.QtQuick import QQuickItem
    import ft_avatar_settings
    import ft_settings
    import test_appearance
except ImportError as e:  # (a PC without PySide6)
    print(f"no PySide6 here: {e}")
    sys.exit(77)


# A picture the page can show: one transparent pixel, where test_appearance's program writes a word.
def _chunk(kind, data):
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))


PNG = (b"\x89PNG\r\n\x1a\n" + _chunk(b"IHDR", struct.pack(">IIBBBBB", 1, 1, 8, 6, 0, 0, 0))
       + _chunk(b"IDAT", zlib.compress(b"\x00" * 5)) + _chunk(b"IEND", b""))
WORD = 'b"png " + os.environ.get("FT_HANDS_VIEW_MODEL", "an avatar").encode()'


class Page(unittest.TestCase):
    def setUp(self):
        self.app = QGuiApplication.instance() or QGuiApplication([])
        tmp = Path(tempfile.mkdtemp(dir=HOME))
        fake = tmp / "fake.py"
        self.assertIn(WORD, test_appearance.FAKE)
        fake.write_text(test_appearance.FAKE.replace(WORD, repr(PNG)))
        old = ft_avatar_settings.tool_command
        ft_avatar_settings.tool_command = lambda *cmd: [sys.executable, str(fake), *cmd[1:]]
        self.addCleanup(setattr, ft_avatar_settings, "tool_command", old)
        self.conf = tmp / "frametop.conf"
        self.b = ft_avatar_settings.Backend(conf=str(self.conf), folder=str(tmp / "avatars"), cache=str(tmp / "thumbs"),
                                            avatar_cache=str(tmp / "avatar-thumbs"), look_cache=str(tmp / "look-thumbs"))
        self.sent = []
        self.b._send = self.sent.append

    def settle(self, seconds=10):
        end, quiet = time.monotonic() + seconds, 0
        while quiet < 5 and time.monotonic() < end:
            self.app.processEvents()
            quiet = 0 if self.b._running is not None or self.b._jobs or self.b._ipc.pending() else quiet + 1
            time.sleep(0.01)

    def click(self, window, item):
        """A left click in the middle of an item, as the window gets one from a mouse."""
        at = item.mapToScene(QPointF(item.width() / 2, item.height() / 2))
        self.assertTrue(0 <= at.x() < window.width() and 0 <= at.y() < window.height(), f"{item.objectName()} is outside the window")
        for kind, held in ((QEvent.MouseButtonPress, Qt.LeftButton), (QEvent.MouseButtonRelease, Qt.NoButton)):
            QCoreApplication.sendEvent(window, QMouseEvent(kind, at, window.mapToGlobal(at), Qt.LeftButton, held, Qt.NoModifier))
        self.settle(2)

    def test_every_look_has_a_card_to_click(self):
        errors = []
        engine = QQmlApplicationEngine()
        engine.warnings.connect(lambda ws: errors.extend(w.toString() for w in ws))
        ft_settings.load(engine, ft_settings.Settings(start="appearance", backends={"avatar": self.b}))
        if not engine.rootObjects():
            self.skipTest("Frametop Settings didn't load here (no Kirigami?): " + "; ".join(errors[:3]))
        self.settle()
        # (a page is made before the window takes it, as every section's is: Qt says so once)
        seen = sorted({e.split(": ", 1)[-1] for e in errors if "AvatarPages.qml" in e and "not placed in the graphics scene" not in e})
        self.assertEqual(seen, [])
        window = engine.rootObjects()[0]
        window.setWidth(1200)
        window.setHeight(2400)   # the whole page at once, so a click reaches any card
        self.settle(2)
        self.assertIsNone(window.findChild(QObject, "styleBox"))   # the list that hid the last five
        looks = window.findChild(QObject, "handLooks")
        self.assertEqual(looks.property("count"), len(hand_models.STYLES))
        self.assertEqual(looks.property("count"), 15)

        def card_at():   # (asked again after a change: the cards are made anew from the new list)
            return [QMetaObject.invokeMethod(looks, "itemAt", Q_RETURN_ARG(QQuickItem), Q_ARG(int, i)) for i in range(15)]
        cards = card_at()
        self.assertEqual([c.objectName() for c in cards], ["handLook-" + s for s, _ in hand_models.STYLES])
        for card in cards:   # each has room on the page, a name and its picture
            self.assertTrue(card.property("visible") and card.width() > 40 and card.height() > 40, card.objectName())
            self.assertTrue(card.property("modelData")["thumb"].startswith("file://"), card.objectName())
        self.assertEqual([c.objectName() for c in cards if c.property("highlighted")], ["handLook-quest"])
        self.assertFalse(window.findChild(QObject, "handLooksNote").property("visible"))
        for name in ("ninja", "neon"):   # two of the five the list hid, by a click
            self.click(window, card_at()[[s for s, _ in hand_models.STYLES].index(name)])
            self.assertEqual((self.sent[-1], self.b.style), ("style " + name, name), "clicked " + name)
            self.assertEqual([c.objectName() for c in card_at() if c.property("highlighted")], ["handLook-" + name])
        self.assertIn("HANDS_VIEW_STYLE=neon", self.conf.read_text())
        self.assertEqual(window.findChild(QObject, "handModels").property("count"), 6)


if __name__ == "__main__":
    unittest.main()
