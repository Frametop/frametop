"""A profile's PC window panels open again with it (ft_profilewindows.py, docs/profiles.md "PC apps"):
a panel whose window closed keeps what starts its app in the profiles, opening the profile starts it
(or takes a window of it with no panel) at the panel's place under its new id, and a PC that doesn't
answer, or that desktopless mode pulls, is left alone. The PC's API and ft-stream are test_windows'
fakes."""
import importlib
import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from test_windows import WindowTest  # noqa: E402

import ft_profilewindows  # noqa: E402

NAUTILUS = {"address": "0x66bb10", "app": "org.gnome.Nautilus.desktop", "class": "org.gnome.Nautilus",
            "title": "Home", "width": 1280, "height": 800, "output": None}
PLACE = {"pos": [2.4, -1.8, -1.3], "face": [-46.6, -21.6], "roll": 0.0, "metres": 1.2313, "curve_radius": 0.0}


class ProfileWindows(WindowTest):
    def setUp(self):
        super().setUp()
        self.p = importlib.reload(ft_profilewindows)
        self.p.L, self.p.W = self.m, self.w
        sys.modules["ft_profilewindows"] = self.p
        self.said = []
        self.m.log = self.said.append
        # Nautilus as a panel, saved in profile Work at its place, with a dashboard tile.
        self.answers["/api/frametop/windows"] = (200, {"windows": [NAUTILUS], "outputs": []})
        self.run_window("open", "linuxpc", "0x66bb10")
        layout = self.m.load_layout()
        layout["profiles"] = {"Work": {"remote": {"linuxpc-window-66bb10": dict(PLACE, hidden=False)},
                                       "tiles": [["remote:linuxpc-window-66bb10", "t centre"], ["screen:1", "t left"]]},
                              "Other": {"remote": {"linuxpc-window-66bb10": {"pos": [0, 0, -1]}}}}
        self.m.save_layout(layout)

    def profiles(self):
        return self.m.load_layout()["profiles"]

    def close_on_the_pc(self):
        self.answers["/api/frametop/windows"] = (200, {"windows": [], "outputs": []})
        self.run_window("list", "linuxpc")

    def test_a_closed_window_keeps_its_app_in_the_profiles(self):
        self.close_on_the_pc()
        self.assertFalse(any(d.get("window") for d in self.displays()))
        work = self.profiles()["Work"]["remote"]["linuxpc-window-66bb10"]
        self.assertEqual(work["window"], {"host": "linuxpc", "app": "org.gnome.Nautilus.desktop", "size": [1280, 800]})
        self.assertEqual(work["pos"], PLACE["pos"])
        self.assertIn("window", self.profiles()["Other"]["remote"]["linuxpc-window-66bb10"])

    def test_opening_the_profile_starts_it_at_its_place(self):
        self.close_on_the_pc()
        self.answers["/api/frametop/windows/open"] = (200, {"address": "0x77", "title": "Home", "status": True})
        self.api.clear()
        self.assertEqual(self.p.reopen("Work"), 1)
        launch = [c for c in self.api if c[3] == "/api/frametop/windows/open"]
        self.assertEqual([c[4]["app"] for c in launch], ["org.gnome.Nautilus.desktop"])
        [d] = [d for d in self.displays() if d.get("window")]
        self.assertEqual((d["id"], d["app"], d["pc_app"]), ("linuxpc-window-77", "window:0x77", "org.gnome.Nautilus.desktop"))
        self.assertEqual({k: d[k] for k in PLACE}, PLACE)
        profiles = self.profiles()
        self.assertEqual(list(profiles["Work"]["remote"]), ["linuxpc-window-77"])
        self.assertEqual(list(profiles["Other"]["remote"]), ["linuxpc-window-77"])  # every profile that kept it
        self.assertEqual(profiles["Work"]["tiles"], [["remote:linuxpc-window-77", "t centre"], ["screen:1", "t left"]])
        self.assertIn("profile 'Work': started org.gnome.Nautilus.desktop on linuxpc as linuxpc-window-77", self.said)
        self.answers["/api/frametop/windows"] = (200, {"windows": [dict(NAUTILUS, address="0x77")], "outputs": []})
        self.api.clear()
        self.assertEqual(self.p.reopen("Work"), 0)  # open now: nothing started twice
        self.assertFalse(any(c[3] == "/api/frametop/windows/open" for c in self.api))

    def test_a_window_of_it_with_no_panel_is_taken(self):
        self.close_on_the_pc()
        self.answers["/api/frametop/windows"] = (200, {"windows": [dict(NAUTILUS, address="0x88")], "outputs": []})
        self.assertEqual(self.p.reopen("Work"), 1)
        self.assertFalse(any(c[3] == "/api/frametop/windows/open" for c in self.api))
        self.assertEqual([d["id"] for d in self.displays() if d.get("window")], ["linuxpc-window-88"])

    def test_a_panel_left_from_before_is_found_closed_as_the_profile_opens(self):
        # (the window closed while nothing asked the PC: the panel is still in the layout)
        self.answers["/api/frametop/windows"] = (200, {"windows": [], "outputs": []})
        self.answers["/api/frametop/windows/open"] = (200, {"address": "0x77", "status": True})
        self.assertEqual(self.p.reopen("Work"), 1)
        self.assertEqual([d["id"] for d in self.displays() if d.get("window")], ["linuxpc-window-77"])

    def test_a_pc_that_doesnt_answer_keeps_it_for_next_time(self):
        self.close_on_the_pc()
        self.answers["/api/frametop/windows"] = (0, None)
        self.assertEqual(self.p.reopen("Work"), 0)
        self.assertIn("window", self.profiles()["Work"]["remote"]["linuxpc-window-66bb10"])
        self.assertTrue(any("linuxpc's window panels weren't opened" in s for s in self.said))

    def test_a_launch_the_pc_refuses_keeps_it(self):
        self.close_on_the_pc()
        self.answers["/api/frametop/windows/open"] = (400, {"error": "no app org.gnome.Nautilus.desktop"})
        self.assertEqual(self.p.reopen("Work"), 0)
        self.assertIn("linuxpc-window-66bb10", self.profiles()["Work"]["remote"])

    def test_desktopless_mode_starts_a_pulled_pcs_apps(self):
        self.close_on_the_pc()
        layout = self.m.load_layout()
        layout["hosts"][0]["desktopless"] = True
        layout["profiles"]["Work"]["desktopless"] = {"on": True, "places": {}}
        self.m.save_layout(layout)
        self.api.clear()
        self.assertEqual(self.p.reopen("Work"), 0)
        self.assertEqual(self.api, [])

    def test_an_app_known_by_its_class_alone_is_forgotten(self):
        self.answers["/api/frametop/windows"] = (200, {"windows": [dict(NAUTILUS, address="0x99", app=None)], "outputs": []})
        self.run_window("open", "linuxpc", "0x99")
        layout = self.m.load_layout()
        layout["profiles"]["Work"]["remote"]["linuxpc-window-99"] = {"pos": [0, 0, -1]}
        self.m.save_layout(layout)
        self.answers["/api/frametop/windows"] = (200, {"windows": [], "outputs": []})
        self.run_window("list", "linuxpc")
        self.assertNotIn("linuxpc-window-99", self.profiles()["Work"]["remote"])

    def test_save_records_the_app(self):
        layout = self.m.load_layout()
        remote = {"linuxpc-window-66bb10": {"pos": [0, 0, -1]}}
        self.p.record(layout, remote)
        self.assertEqual(remote["linuxpc-window-66bb10"]["window"]["app"], "org.gnome.Nautilus.desktop")

    def test_an_open_panel_of_it_is_moved_there_not_started_twice(self):
        self.close_on_the_pc()
        self.answers["/api/frametop/windows"] = (200, {"windows": [dict(NAUTILUS, address="0xaa")], "outputs": []})
        self.run_window("open", "linuxpc", "0xaa")   # opened again by hand: a panel the profile doesn't have
        self.api.clear()
        self.assertEqual(self.p.reopen("Work"), 1)
        self.assertFalse(any(c[3] == "/api/frametop/windows/open" for c in self.api))
        [d] = [d for d in self.displays() if d.get("window")]
        self.assertEqual(d["id"], "linuxpc-window-aa")
        self.assertEqual({k: d[k] for k in PLACE}, PLACE)
        self.assertEqual(list(self.profiles()["Work"]["remote"]), ["linuxpc-window-aa"])
        self.assertIn("profile 'Work': moved org.gnome.Nautilus.desktop on linuxpc as linuxpc-window-aa", self.said)

    def test_a_moved_panel_is_shown_or_hidden_as_the_profile_has_it(self):
        d = {"id": "linuxpc-window-aa", "pos": [0, 0, -1]}
        self.p.adopt(d, dict(PLACE, hidden=True))
        self.assertTrue(d["hidden"])
        self.p.adopt(d, dict(PLACE))
        self.assertNotIn("hidden", d)
        self.assertEqual({k: d[k] for k in PLACE}, PLACE)

    def test_no_app_is_started_with_no_room_for_its_panel(self):
        self.close_on_the_pc()
        self.m.REMOTE_MAX = len(self.m.remote_displays(self.m.load_layout()))
        self.api.clear()
        self.assertEqual(self.p.reopen("Work"), 0)
        self.assertFalse(any(c[3] == "/api/frametop/windows/open" for c in self.api))
        self.assertTrue(any("at most" in s for s in self.said))

    def test_a_new_panel_never_takes_an_id_a_profile_keeps(self):
        self.close_on_the_pc()
        self.answers["/api/frametop/windows"] = (200, {"windows": [dict(NAUTILUS, title="Other")], "outputs": []})
        self.run_window("open", "linuxpc", "0x66bb10")   # the PC gave the address to another window
        self.assertEqual([d["id"] for d in self.displays() if d.get("window")], ["linuxpc-window-66bb10-2"])

    def test_each_profile_keeps_the_size_it_was_saved_with(self):
        layout = self.m.load_layout()
        layout["profiles"]["Work"]["remote"]["linuxpc-window-66bb10"]["window"] = {
            "host": "linuxpc", "app": "org.gnome.Nautilus.desktop", "size": [1000, 700]}
        self.m.save_layout(layout)
        self.close_on_the_pc()
        self.assertEqual(self.profiles()["Work"]["remote"]["linuxpc-window-66bb10"]["window"]["size"], [1000, 700])
        self.assertEqual(self.profiles()["Other"]["remote"]["linuxpc-window-66bb10"]["window"]["size"], [1280, 800])

    def test_rekey_leaves_a_profiles_own_place_for_the_new_id(self):
        layout = {"profiles": {"A": {"remote": {"old": {"pos": [1]}, "new": {"pos": [2]}}}}}
        self.p.rekey(layout, "old", "new")
        self.assertEqual(layout["profiles"]["A"]["remote"], {"old": {"pos": [1]}, "new": {"pos": [2]}})


if __name__ == "__main__":
    unittest.main()
