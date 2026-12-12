"""Frametop Settings' Mice & keyboards page: the roles each device is offered, and what they're called.
A keyboard alone (no mouse node) isn't offered 3D pointer: it steers nothing, and as one its shortcuts
didn't work (a TK-KB006 set to it, 2026-12-12). Keyboard + 3D pointer is offered only with both
nodes. A role already saved stays in the list, and a disconnected device is offered all of them.
The relay's "passthrough" is called Keyboard; Keyboard alt/meta swap, offered for anything with keys, is
Keyboard with the keyboard's Alt and Meta swapped. Every role has a hint for its tooltip. Loads
without QML warnings. The relay is a fake (its node list is set here). Needs PySide6 and Kirigami
(the image's python3).
Run: python3 input-settings/test/test_devices_page.py"""
import os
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
import ft_settings  # noqa: E402  (Frametop Settings, the window these pages are in)
from PySide6.QtGui import QGuiApplication  # noqa: E402
from PySide6.QtQml import QQmlApplicationEngine  # noqa: E402


def node(device, name, kinds, role):
    return {"id": device, "name": name, "bus": "bluetooth", "kinds": kinds, "path": f"/dev/input/{name}",
            "role": role, "grabbed": role == "pointer", "uinput": False}


class Page(unittest.TestCase):
    def offered(self, nodes, rules=None):
        """{device id: the role values its box offers}, and the page's QML warnings"""
        app = QGuiApplication.instance() or QGuiApplication([])
        if rules is not None:
            os.makedirs(os.path.dirname(fis.RULES_PATH), exist_ok=True)
            with open(fis.RULES_PATH, "w") as f:
                f.write(rules)
            self.addCleanup(os.remove, fis.RULES_PATH)
        b = fis.Backend()
        b._send = lambda text, to=fis.RELAY: True
        b._relay_ok = False  # (True: it asks the relay, and the nodes set here go)
        b.notifier.setEnabled(False)  # a relay running here answers with its own devices
        b._nodes = nodes
        errors = []
        engine = QQmlApplicationEngine()
        engine.warnings.connect(lambda ws: errors.extend(w.toString() for w in ws))
        ft_settings.load(engine, ft_settings.Settings(start="devices", backends={"input": b}))
        if not engine.rootObjects():
            self.skipTest("Frametop Settings didn't load here (no Kirigami?): " + "; ".join(errors[:3]))
        root = engine.rootObjects()[0]
        root.setProperty("visible", True)  # a ListView makes its rows only with room for them
        b.devicesChanged.emit()
        deadline = time.monotonic() + 0.5
        while time.monotonic() < deadline:
            app.processEvents()
            time.sleep(0.01)
        self.engine = engine  # kept: the page lives as long as it
        boxes = {}

        def walk(item):  # a row's controls are its contentItem's: in the item tree, not the object tree
            for c in item.childItems():
                if c.objectName().startswith("role:"):
                    boxes[c.objectName()[5:]] = c
                walk(c)
        walk(root.property("contentItem"))
        offered = {d: [r["value"] for r in box.property("model")] for d, box in boxes.items()}
        lines = (ROOT / "input-settings" / "InputPages.qml").read_text().split("\n")
        first = next(i for i, t in enumerate(lines) if "id: devicesPage" in t) + 1
        last = next(i for i in range(first, len(lines)) if "// ------" in lines[i]) + 1
        mine = [e for e in errors if any(f"InputPages.qml:{n}:" in e for n in range(first - 1, last + 1))
                and "not placed in the graphics scene" not in e]
        return offered, mine

    def test_a_keyboard_alone_is_not_offered_3d_pointer(self):
        offered, warnings = self.offered([node("bt:1", "TK-KB006 Keyboard", ["keyboard"], "passthrough"),
                                          node("usb:2", "Plain Mouse", ["mouse"], "pointer"),
                                          node("bt:3", "Pad Keys", ["keyboard", "mouse"], "combo")])
        self.assertEqual(warnings, [])
        self.assertEqual(offered["bt:1"], ["passthrough", "passthrough_swap", "ignore"])
        self.assertEqual(offered["usb:2"], ["pointer", "passthrough", "ignore"])     # no keys: no swap
        self.assertEqual(offered["bt:3"], ["pointer", "passthrough", "passthrough_swap", "combo", "ignore"])

    def test_a_role_already_saved_stays_offered(self):
        offered, _ = self.offered([node("bt:1", "TK-KB006 Keyboard", ["keyboard"], "pointer")],
                                  rules='{"devices": {"bt:1": {"role": "pointer"}}}')
        self.assertEqual(offered["bt:1"], ["pointer", "passthrough", "passthrough_swap", "ignore"])


class Names(unittest.TestCase):
    def test_passthrough_is_called_keyboard(self):
        self.assertEqual(fis.ROLE_LABELS["passthrough"], "Keyboard")

    def test_every_role_has_a_hint(self):
        b = fis.Backend.__new__(fis.Backend)
        roles = fis.Backend.roles.fget(b)
        self.assertEqual([r["value"] for r in roles], list(fis.ROLE_LABELS))
        self.assertTrue(all(r["hint"] for r in roles))


if __name__ == "__main__":
    unittest.main()
