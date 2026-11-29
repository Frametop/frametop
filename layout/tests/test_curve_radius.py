"""A screen's curve radius set by hand (screens[i]["curve_radius"], Frametop Settings): what
ft-layout reads from the layout and sends ft-screens ("curveset"), which keeps it only while it
runs. A made-up layout and a fake socket; nothing reaches ft-screens."""
import importlib.util
import pathlib
import tempfile
import unittest

TMP = tempfile.TemporaryDirectory()


def load_layout_module():
    path = pathlib.Path(__file__).resolve().parents[1] / "ft_layout.py"
    spec = importlib.util.spec_from_file_location("layout_curve_radius_layout", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    module.CONF_PATH = str(pathlib.Path(TMP.name) / "frametop.conf")  # none: the screens backend
    module.LAYOUT_PATH = str(pathlib.Path(TMP.name) / "layout.json")
    return module


L = load_layout_module()


class Sock:
    def __init__(self, fail=False):
        self.asked, self.fail = [], fail

    def ask(self, cmd):
        self.asked.append(cmd)
        if self.fail:
            raise RuntimeError("unknown command")
        return "ok 0.000 0.000"


def layout(*radii):
    return {"screens": [{"size": [1920, 1080], **({} if r is None else {"curve_radius": r})} for r in radii]}


class CurveRadius(unittest.TestCase):
    def test_read_from_the_layout(self):
        lay = layout(1.5, None, 0, "wide", -2)
        self.assertEqual([L.curve_radius(lay, i) for i in range(6)], [1.5, 0.0, 0.0, 0.0, 0.0, 0.0])

    def test_each_screen_is_sent_its_own_automatic_too(self):
        sock = Sock()
        L.send_curve_radii(sock, layout(1.5, None, 0.8))
        # (0 as well: a radius ft-screens still has from the profile open before is taken back)
        self.assertEqual(sock.asked, ["curveset 1 1.500", "curveset 2 0.000", "curveset 3 0.800"])

    def test_an_older_ft_screens_is_asked_once(self):
        sock = Sock(fail=True)
        L.send_curve_radii(sock, layout(1.5, 2))
        self.assertEqual(sock.asked, ["curveset 1 1.500"])


if __name__ == "__main__":
    unittest.main()
