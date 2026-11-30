"""Remote Displays' stream settings per route (the dongle or a direct link, and the network): what
the backend's model says, what its slots ask ft-layout, and the rows on each display's settings
form, with the host's Connection list. HOME is a temp folder and ft-layout/ft-screens are never
run. Needs PySide6 and Kirigami (the image's python3).

  python3 remote-displays/test/test_route_settings.py
"""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_app_windows import ADDRESS, Base, items, set_hosts, spin  # noqa: E402
import ft_settings  # noqa: E402
from PySide6.QtCore import QMetaObject  # noqa: E402
from PySide6.QtQml import QQmlApplicationEngine  # noqa: E402


def make_host(*, kind="vibepollo", direct=None, routes=None, route=None):
    disp = {
        "id": "pc-main",
        "client": "frametop-pc-main",
        "app": "apple:physical" if kind == "apple" else "monitor",
        "label": "Main",
        "size": [2560, 1440],
        "fps": 60,
        "bitrate": 20000,
    }
    if routes is not None:
        disp["routes"] = routes
    entry = {"name": "PC", "address": ADDRESS, "kind": kind, "displays": [disp]}
    if direct is not None:
        entry["direct"] = direct
    if route is not None:
        entry["route"] = route
    return entry


NETWORK_KEYS = ("networkOwn", "networkWidth", "networkHeight", "networkFps", "networkBitrate")


class BackendTest(Base):
    def test_the_network_has_the_dongles_settings_until_it_has_its_own(self):
        set_hosts(make_host(direct=["10.0.0.9"]))
        d = self.b.hosts[0]["displays"][0]
        self.assertEqual([d[k] for k in NETWORK_KEYS], [False, 2560, 1440, 60, 20000])
        self.assertFalse(d["hasRoutes"])

        set_hosts(make_host(direct=["10.0.0.9"], routes={"network": {"size": [1920, 1080], "bitrate": 0}}))
        d = self.b.hosts[0]["displays"][0]
        self.assertEqual([d[k] for k in NETWORK_KEYS], [True, 1920, 1080, 60, 0])  # the fps it left out: the dongle's
        self.assertEqual((d["width"], d["height"], d["fps"], d["bitrate"]), (2560, 1440, 60, 20000))
        self.assertTrue(d["hasRoutes"])

    def test_a_direct_routes_own_settings_show_in_the_dongle_row(self):
        set_hosts(make_host(direct=["10.0.0.9"], routes={"direct": {"fps": 90, "bitrate": 35000}}))
        d = self.b.hosts[0]["displays"][0]
        self.assertEqual((d["directWidth"], d["directHeight"], d["directFps"], d["directBitrate"]),
                         (2560, 1440, 90, 35000))
        # The network doesn't stream with those (ft-stream gives a direct route's own to the dongle
        # alone, stream/route_settings.h): its row says so, with what it does stream with. It said
        # "Same as dongle" with the direct route's values (council, 2026-11-29).
        self.assertEqual([d[k] for k in NETWORK_KEYS], [True, 2560, 1440, 60, 20000])
        self.assertTrue(d["directOwn"])

    def test_the_rows_say_what_each_route_streams_with(self):
        set_hosts(make_host(direct=["10.0.0.9"], routes={"direct": {"size": [1280, 720], "fps": 90, "bitrate": 35000},
                                                         "network": {"bitrate": 10000}}))
        d = self.b.hosts[0]["displays"][0]
        self.assertEqual((d["directWidth"], d["directHeight"], d["directFps"], d["directBitrate"]),
                         (1280, 720, 90, 35000))
        self.assertEqual([d[k] for k in NETWORK_KEYS], [True, 2560, 1440, 60, 10000])
        set_hosts(make_host(direct=["10.0.0.9"], routes={"direct": {"fps": 500, "bitrate": -1}}))
        d = self.b.hosts[0]["displays"][0]   # (values ft-stream won't take aren't shown as if it did,
        self.assertEqual((d["directFps"], d["directBitrate"], d["directOwn"], d["networkOwn"]),
                         (60, 20000, True, False))                    # but they're there for Apply to clear)
        set_hosts(make_host(direct=["10.0.0.9"], routes={"direct": {"note": "mine"}}))
        d = self.b.hosts[0]["displays"][0]   # (a key that's no setting is none of the row's)
        self.assertEqual((d["directOwn"], d["hasRoutes"]), (False, False))

    def test_a_display_gone_since_the_page_listed_it_is_said_not_raised(self):
        said = []
        self.b.message.connect(lambda text, bad: said.append((text, bad)))
        self.b.setStream("pc-gone", 1920, 1080, 60, 20000)
        self.assertEqual((self.ran, said), ([], [("no remote display 'pc-gone'", True)]))

    def test_the_dongle_rows_apply_sets_the_displays_own_and_clears_a_direct_routes(self):
        set_hosts(make_host(direct=["10.0.0.9"]))
        self.b.setStream("pc-main", 3840, 2160, 90, 35000)
        self.assertEqual(self.ran, [("remote", "set", "pc-main", "size=3840x2160", "fps=90", "bitrate=35000")])

        self.ran.clear()
        set_hosts(make_host(direct=["10.0.0.9"], routes={"direct": {"fps": 90}, "network": {"fps": 30}}))
        self.b.setStream("pc-main", 2560, 1440, 90, 20000)
        self.assertEqual(self.ran, [("remote", "set", "pc-main", "size=2560x1440", "fps=90", "bitrate=20000",
                                     "direct.fps=")])

    def test_applying_the_dongle_row_leaves_the_networks_stream_as_it_was(self):
        # A layout from before: the dongle at 120 fps and 80 Mbit/s, the network on the display's own.
        # The dongle's become the display's own, which the network would follow: it keeps its own.
        set_hosts(make_host(direct=["10.0.0.9"], routes={"direct": {"fps": 120, "bitrate": 80000}}))
        self.b.setStream("pc-main", 2560, 1440, 120, 100000)
        self.assertEqual(self.ran, [("remote", "set", "pc-main", "size=2560x1440", "fps=120", "bitrate=100000",
                                     "direct.fps=", "direct.bitrate=", "network.fps=60", "network.bitrate=20000")])
        self.ran.clear()   # (what the network has of its own already stays; the rest is kept the same way)
        set_hosts(make_host(direct=["10.0.0.9"], routes={"direct": {"size": [1280, 720]}, "network": {"fps": 30}}))
        self.b.setStream("pc-main", 1280, 720, 60, 20000)
        self.assertEqual(self.ran, [("remote", "set", "pc-main", "size=1280x720", "fps=60", "bitrate=20000",
                                     "direct.size=", "network.size=2560x1440")])

    def test_a_network_setting_ft_stream_wont_take_is_no_setting_of_its_own_to_keep(self):
        # A layout written by hand (council, 2026-11-29): ft-stream leaves fps 500 out, so the
        # network streams at the display's 60, which the dongle's Apply must keep for it.
        set_hosts(make_host(direct=["10.0.0.9"], routes={"direct": {"fps": 120}, "network": {"fps": 500}}))
        self.b.setStream("pc-main", 2560, 1440, 120, 20000)
        self.assertEqual(self.ran, [("remote", "set", "pc-main", "size=2560x1440", "fps=120", "bitrate=20000",
                                     "direct.fps=", "network.fps=60")])
        self.ran.clear()   # (and one no route can have isn't asked for: ft-layout would refuse them all)
        host = make_host(direct=["10.0.0.9"], routes={"direct": {"fps": 120}})
        host["displays"][0]["bitrate"] = 600000
        set_hosts(host)
        self.b.setStream("pc-main", 2560, 1440, 120, 20000)
        self.assertEqual(self.ran, [("remote", "set", "pc-main", "size=2560x1440", "fps=120", "bitrate=20000",
                                     "direct.fps=", "network.fps=60")])

    def test_same_as_dongle_makes_a_direct_routes_own_the_displays(self):
        set_hosts(make_host(direct=["10.0.0.9"], routes={"direct": {"fps": 120, "bitrate": 80000}}))
        self.b.setNetworkStream("pc-main", False, 0, 0, 60, 0)
        self.assertEqual(self.ran, [("remote", "set", "pc-main", "fps=120", "bitrate=80000", "direct.fps=",
                                     "direct.bitrate=", "network.size=", "network.fps=", "network.bitrate=")])

    def test_the_network_rows_apply_sets_all_of_its_own_or_none(self):
        set_hosts(make_host(direct=["10.0.0.9"]))
        self.b.setNetworkStream("pc-main", True, 1920, 1080, 30, 8000)
        self.assertEqual(self.ran, [("remote", "set", "pc-main",
                                     "network.size=1920x1080", "network.fps=30", "network.bitrate=8000")])
        self.ran.clear()
        self.b.setNetworkStream("pc-main", False, 1920, 1080, 30, 8000)
        self.assertEqual(self.ran, [("remote", "set", "pc-main", "network.size=", "network.fps=", "network.bitrate=")])
        self.ran.clear()
        self.b.setNetworkStream("pc-main", True, 0, 0, 30, -1)  # a Mac's main display: one size, its own bitrate
        self.assertEqual(self.ran, [("remote", "set", "pc-main", "network.size=", "network.fps=30", "network.bitrate=")])


class PageTest(Base):
    def load_page(self, *hosts):
        set_hosts(*hosts)
        self.b.changed.emit()
        self.settings = ft_settings.Settings(start="remote-displays", backends={"remote": self.b})
        self.engine = QQmlApplicationEngine()
        self.warnings = []
        self.engine.warnings.connect(lambda ws: self.warnings.extend(w.toString() for w in ws))
        if not ft_settings.load(self.engine, self.settings):
            self.skipTest("main.qml didn't load here (no Kirigami?): " + "; ".join(self.warnings[:3]))
        self.root = self.engine.rootObjects()[0]
        self.addCleanup(self._close_engine)
        spin(self.app, seconds=0.3)

    def _close_engine(self):
        self.engine.deleteLater()
        spin(self.app, seconds=0.05)

    def one(self, name):
        found = [i for i in items(self.root.contentItem()) if i.objectName() == name]
        self.assertEqual(len(found), 1, f"expected one {name}, got {len(found)}")
        return found[0]

    def expand_first_display(self):
        # Toggle the configure ToolButton ("Stream & size settings") to reveal the display form.
        btn = next(i for i in items(self.root.contentItem())
                   if i.property("text") == "Stream & size settings")
        QMetaObject.invokeMethod(btn, "clicked")
        spin(self.app, seconds=0.1)

    def no_warnings(self):
        self.assertEqual([w for w in self.warnings if "not placed in the graphics scene" not in w], [])

    def test_a_host_without_a_dongle_has_one_row_the_networks(self):
        self.load_page(make_host())
        self.expand_first_display()
        self.assertTrue(self.one("routeRow-direct").property("visible"))
        self.assertFalse(self.one("routeRow-network").property("visible"))
        self.assertEqual([i.property("text") for i in items(self.root.contentItem())
                          if i.property("text") in ("Stream:", "Dongle / direct:")], [])
        self.no_warnings()

    def test_the_dongle_row_applies_the_displays_own_settings(self):
        self.load_page(make_host(direct=["10.0.0.9"]))
        self.expand_first_display()
        self.assertTrue(self.one("routeRow-network").property("visible"))
        self.assertTrue(self.one("networkSame").property("checked"))
        self.assertFalse(self.one("routeFps-network").property("visible"))  # hidden while it's the dongle's
        self.assertFalse(self.one("routeApply-direct").property("enabled"))
        self.assertFalse(self.one("routeApply-network").property("enabled"))

        self.one("streamWidth").setProperty("value", 3840)
        self.one("streamHeight").setProperty("value", 2160)
        self.one("routeBitrate-direct").setProperty("value", 35)
        spin(self.app, seconds=0.1)
        apply_btn = self.one("routeApply-direct")
        self.assertTrue(apply_btn.property("enabled"))
        QMetaObject.invokeMethod(apply_btn, "clicked")
        spin(self.app, seconds=0.1)
        self.assertEqual(self.ran, [("remote", "set", "pc-main", "size=3840x2160", "fps=60", "bitrate=35000")])
        self.no_warnings()

    def test_the_network_row_takes_its_own_size_and_goes_back_to_the_dongles(self):
        self.load_page(make_host(direct=["10.0.0.9"]))
        self.expand_first_display()
        same = self.one("networkSame")
        same.setProperty("checked", False)
        spin(self.app, seconds=0.1)
        self.assertTrue(self.one("routeFps-network").property("visible"))
        self.assertEqual(self.one("networkWidth").property("value"), 2560)  # it starts from the dongle's
        self.one("networkWidth").setProperty("value", 1920)
        self.one("networkHeight").setProperty("value", 1080)
        self.one("routeBitrate-network").setProperty("value", 10)
        spin(self.app, seconds=0.1)
        apply_btn = self.one("routeApply-network")
        self.assertTrue(apply_btn.property("enabled"))
        QMetaObject.invokeMethod(apply_btn, "clicked")
        spin(self.app, seconds=0.1)
        self.assertEqual(self.ran, [("remote", "set", "pc-main",
                                     "network.size=1920x1080", "network.fps=60", "network.bitrate=10000")])
        self.no_warnings()

    def test_a_network_with_its_own_settings_shows_them_and_the_switch_clears_them(self):
        self.load_page(make_host(direct=["10.0.0.9"], routes={"network": {"size": [1920, 1080], "fps": 30,
                                                                          "bitrate": 8000}}))
        self.expand_first_display()
        same = self.one("networkSame")
        self.assertFalse(same.property("checked"))
        self.assertEqual((self.one("networkWidth").property("value"),
                          self.one("networkHeight").property("value"),
                          self.one("routeFps-network").property("currentValue"),
                          self.one("routeBitrate-network").property("value")), (1920, 1080, 30, 8))
        self.assertFalse(self.one("routeApply-network").property("enabled"))
        same.setProperty("checked", True)
        spin(self.app, seconds=0.1)
        apply_btn = self.one("routeApply-network")
        self.assertTrue(apply_btn.property("enabled"))
        QMetaObject.invokeMethod(apply_btn, "clicked")
        spin(self.app, seconds=0.1)
        self.assertEqual(self.ran, [("remote", "set", "pc-main", "network.size=", "network.fps=", "network.bitrate=")])
        self.no_warnings()

    def test_a_macs_main_display_has_no_size_or_bitrate_of_its_own_over_the_network(self):
        self.load_page(make_host(kind="apple", direct=["10.0.0.9"]))
        self.expand_first_display()
        self.one("networkSame").setProperty("checked", False)
        spin(self.app, seconds=0.1)
        self.assertFalse(self.one("networkPicker").property("visible"))
        self.assertFalse(self.one("routeBitrate-network").property("visible"))
        self.one("routeFps-network").setProperty("currentIndex", 0)
        spin(self.app, seconds=0.1)
        fps = self.one("routeFps-network").property("currentValue")
        QMetaObject.invokeMethod(self.one("routeApply-network"), "clicked")
        spin(self.app, seconds=0.1)
        self.assertEqual(self.ran, [("remote", "set", "pc-main", "network.size=", f"network.fps={fps}",
                                     "network.bitrate=")])
        self.no_warnings()

    def test_a_direct_routes_own_settings_can_be_applied_away_even_when_they_match(self):
        # Apply was off while the row's values were the display's own, so a direct route's own
        # settings equal to them could never be cleared (council, 2026-11-29).
        self.load_page(make_host(direct=["10.0.0.9"], routes={"direct": {"fps": 60, "bitrate": 20000}}))
        self.expand_first_display()
        apply_btn = self.one("routeApply-direct")
        self.assertTrue(apply_btn.property("enabled"))
        QMetaObject.invokeMethod(apply_btn, "clicked")
        spin(self.app, seconds=0.1)
        self.assertEqual(self.ran, [("remote", "set", "pc-main", "size=2560x1440", "fps=60", "bitrate=20000",
                                     "direct.fps=", "direct.bitrate=")])
        self.no_warnings()

    def test_a_macs_dongle_row_has_no_bitrate_and_keeps_the_saved_one(self):
        self.load_page(make_host(kind="apple", direct=["10.0.0.9"]))
        self.expand_first_display()
        self.assertFalse(self.one("routeBitrate-direct").property("visible"))
        self.one("routeBitrate-direct").setProperty("value", 35)   # (hidden: it changes nothing)
        spin(self.app, seconds=0.1)
        self.assertFalse(self.one("routeApply-direct").property("enabled"))
        self.one("routeFps-direct").setProperty("currentIndex", 0)
        spin(self.app, seconds=0.1)
        fps = self.one("routeFps-direct").property("currentValue")
        QMetaObject.invokeMethod(self.one("routeApply-direct"), "clicked")
        spin(self.app, seconds=0.1)
        self.assertEqual(self.ran, [("remote", "set", "pc-main", "size=2560x1440", f"fps={fps}", "bitrate=20000")])
        self.no_warnings()

    def test_the_connection_list_shows_the_hosts_saved_route(self):
        # It showed "Auto (dongle when it's up)" whatever was saved (user, 2026-11-29).
        for route, text in (("network", "Network only"), ("dongle", "Dongle only"), (None, "Auto (dongle when it's up)")):
            with self.subTest(route=route):
                self.load_page(make_host(direct=["10.0.0.9"], route=route))
                box = self.one("hostRoute")
                self.assertEqual(box.property("currentValue"), route or "auto")
                self.assertEqual(box.property("currentText"), text)
                self._close_engine()


if __name__ == "__main__":
    unittest.main()
