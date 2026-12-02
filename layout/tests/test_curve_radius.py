"""A screen's curve radius set by hand (screens[i]["curve_radius"], Frametop Settings): what
ft-layout reads from the layout and sends ft-screens ("curveset"), which keeps it only while it
runs. And the one a panel's bar menu sets (ft-layout curve-radius, ft_curveradius): kept for a
desktop screen or a remote display, sent as a remote display is placed, and saved with a profile.
A made-up layout and a fake socket; nothing reaches ft-screens."""
import importlib.util
import pathlib
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
import ft_curveradius  # noqa: E402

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


def remote_layout(**display):
    return {"screens": [{"size": [1920, 1080]}, {"size": [1920, 1080], "curve": 2.0}],
            "hosts": [{"name": "PC", "address": "10.0.0.2",
                       "displays": [dict({"id": "pc-main", "screen": 101, "size": [2560, 1440]}, **display)]}]}


class BarMenuRadius(unittest.TestCase):
    def keep(self, lay, n, radius):
        with mock.patch.object(ft_curveradius.L, "screen_count", return_value=len(lay["screens"])):
            return ft_curveradius.keep(lay, n, radius)

    def test_what_it_takes(self):
        self.assertEqual(ft_curveradius.parse(["101", "1.5004"]), (101, 1.5))
        self.assertEqual(ft_curveradius.parse(["2", "0"]), (2, 0.0))
        for args in (["1"], ["x", "1"], ["1", "0.1"], ["1", "25"], ["1", "nan"], ["1", "wide"], ["-1", "1"]):
            with self.subTest(args=args), self.assertRaises(RuntimeError):
                ft_curveradius.parse(args)

    def test_a_desktop_screens_is_kept_in_its_entry(self):
        lay = remote_layout()
        self.assertEqual(self.keep(lay, 2, 1.2), "screen 2")
        self.assertEqual(lay["screens"][1], {"size": [1920, 1080], "curve": 1.2, "curve_radius": 1.2})  # curved: at it
        self.keep(lay, 1, 0.8)
        self.assertEqual(lay["screens"][0], {"size": [1920, 1080], "curve_radius": 0.8})   # flat: for when it's curved
        self.keep(lay, 2, 0)
        self.assertEqual(lay["screens"][1], {"size": [1920, 1080], "curve": 1.2, "curve_radius": 0})   # automatic again

    def test_a_remote_displays_is_kept_in_its_entry(self):
        lay = remote_layout(curve=3.0)
        self.assertEqual(self.keep(lay, 101, 1.5), "remote display pc-main")
        d = lay["hosts"][0]["displays"][0]
        self.assertEqual((d["curve_radius"], d["curve"]), (1.5, 1.5))
        with self.assertRaises(RuntimeError):
            self.keep(lay, 102, 1.5)   # no such panel
        with self.assertRaises(RuntimeError):
            self.keep(lay, 3, 1.5)     # nor a third desktop screen

    def test_a_remote_display_is_told_its_radius_before_its_curve(self):
        sock = Sock()
        d = remote_layout(curve=1.5, curve_radius=1.5)["hosts"][0]["displays"][0]
        L.place_remote(sock, 101, d, {"pos": [0, 0, -2], "face": [0, 0], "roll": 0}, (0, 1.6, 0), 0)
        self.assertEqual(sock.asked[1:3], ["curveset 101 1.500", "curve 101 1.500"])
        self.assertEqual(ft_curveradius.told(101, {"curve_radius": "wide"}), "curveset 101 0.000")
        self.assertEqual(ft_curveradius.told(102, {}), "curveset 102 0.000")   # automatic is told too

    def test_a_display_connected_again_where_it_was_is_told_its_radius(self):
        # ft-screens parks a disconnected panel's curve but not that its radius was set by hand, and
        # a panel that comes back where it was isn't placed again (found live, 2026-11-29).
        class Restored(Sock):
            def ask(self, cmd):
                super().ask(cmd)
                return "ok restored" if cmd.startswith("remote 101 start ") else "ok"
        sock = Restored()
        lay = remote_layout(curve=1.5, curve_radius=1.5, client="frametop-pc-main", app="monitor")
        host = lay["hosts"][0]
        self.assertEqual(L.start_remote(sock, 101, host, host["displays"][0]), "ok restored")
        self.assertIn("curveset 101 1.500", sock.asked)

    def test_a_new_panel_is_told_its_radius_and_a_running_one_isnt(self):
        # A new panel isn't always placed after: auto-arrange off, no head pose, a restart for new
        # stream settings (council, 2026-11-29). One still running has it.
        class Running(Sock):
            def ask(self, cmd):
                super().ask(cmd)
                return "ok running"
        lay = remote_layout(curve_radius=1.5, client="frametop-pc-main", app="monitor")
        host = lay["hosts"][0]
        fresh, running = Sock(), Running()
        L.start_remote(fresh, 101, host, host["displays"][0])
        self.assertEqual(fresh.asked[1:], ["curveset 101 1.500"])
        L.start_remote(running, 101, host, host["displays"][0])
        self.assertEqual(len(running.asked), 1)

    def test_an_older_ft_screens_refusing_it_doesnt_stop_the_start(self):
        class Older(Sock):
            def ask(self, cmd):
                super().ask(cmd)
                if cmd.startswith("curveset"):
                    raise RuntimeError("unknown command")
                return "ok"
        lay = remote_layout(curve_radius=1.5, client="frametop-pc-main", app="monitor")
        host = lay["hosts"][0]
        with mock.patch.object(ft_curveradius.L, "log") as log:
            self.assertEqual(L.start_remote(Older(), 101, host, host["displays"][0]), "ok")
        self.assertIn("pc-main", log.call_args[0][0])

    def test_a_profile_keeps_a_remote_displays_radius(self):
        lay = remote_layout(curve=1.5, curve_radius=1.5, pos=[0, 0, -2], face=[0, 0], roll=0, metres=1.2)
        lay["screens"] = [dict(s, pos=[0, 0, -2], face=[0, 0], roll=0) for s in lay["screens"]]
        L.save_named(lay, "Work")
        self.assertEqual(lay["profiles"]["Work"]["remote"]["pc-main"]["curve_radius"], 1.5)
        d = lay["hosts"][0]["displays"][0]
        d.update(curve_radius=0, curve=0)
        L.profile_remotes(lay, "Work")
        self.assertEqual((d["curve_radius"], d["curve"]), (1.5, 1.5))
        # A profile saved before it kept the radius leaves the display's as it is.
        del lay["profiles"]["Work"]["remote"]["pc-main"]["curve_radius"]
        d["curve_radius"] = 0.9
        L.profile_remotes(lay, "Work")
        self.assertEqual(d["curve_radius"], 0.9)


if __name__ == "__main__":
    unittest.main()
