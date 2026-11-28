"""ft-layout screen-size: a desktop screen's edge resize reaches KWin's output and the layout."""
import os
import sys
import unittest
from unittest import mock

sys.path.insert(0, os.path.join(os.path.dirname(__file__), ".."))
import ft_layout as L  # noqa: E402
import ft_screensize  # noqa: E402


class Sock:
    def __init__(self):
        self.asked = []

    def ask(self, text, timeout=10.0):
        self.asked.append(text)
        return "ok"


class ScreenSize(unittest.TestCase):
    def run_it(self, args, screens):
        layout = L.Layout({"screens": screens})
        saved = []
        sock = Sock()
        with mock.patch.object(L, "load_layout", return_value=layout), \
             mock.patch.object(L, "screen_count", return_value=len(screens)), \
             mock.patch.object(L, "save_layout", side_effect=saved.append):
            ft_screensize.command(args, sock)
        return sock.asked, saved

    def test_sends_and_saves(self):
        asked, saved = self.run_it(["2", "2561x1440", "1.83"], [{"size": [1920, 1080]}, {"size": [1920, 1080], "metres": 1.37}])
        self.assertEqual(asked, ["size 2 2562 1440"])   # (even, as the compositor's)
        self.assertEqual(saved[0]["screens"][1], {"size": [2562, 1440], "metres": 1.83})
        self.assertEqual(saved[0]["screens"][0], {"size": [1920, 1080]})

    def test_refuses(self):
        for args in (["3", "1920x1080", "1"], ["1", "100x1080", "1"], ["1", "1920x1080", "40"], ["1", "big", "1"], ["1"]):
            with self.subTest(args=args), self.assertRaises(RuntimeError):
                self.run_it(args, [{}, {}])


if __name__ == "__main__":
    unittest.main()
