"""ft-layout screen-size: a desktop screen's edge resize reaches KWin's output and the layout.
send_sizes: the layout's resolutions reach the screens that have others (a profile opened)."""
import json
import os
import sys
import tempfile
import threading
import time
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

    def test_two_at_once_keep_both(self):
        """A grab between two desktop screens resized both: ft-screens runs two at its release."""
        class Slow:
            def ask(self, text, timeout=10.0):
                time.sleep(0.2)   # (both have loaded the layout by now, were it loaded first)
                return "ok"

        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "layout.json")
            with open(path, "w") as f:
                json.dump({"screens": [{"size": [1920, 1080], "metres": 1.5}, {"size": [1920, 1080], "metres": 1.5}]}, f)
            with mock.patch.object(L, "LAYOUT_PATH", path), mock.patch.object(L, "LOCK_PATH", os.path.join(tmp, "lock")), \
                 mock.patch.object(L, "CONF_PATH", os.path.join(tmp, "frametop.conf")), mock.patch.object(L, "log"):
                runs = [threading.Thread(target=ft_screensize.command, args=(a, Slow()))
                        for a in (["1", "2200x1080", "1.7188"], ["2", "1640x1080", "1.2813"])]
                for t in runs:
                    t.start()
                for t in runs:
                    t.join()
            with open(path) as f:
                screens = json.load(f)["screens"]
        self.assertEqual([d["size"] for d in screens], [[2200, 1080], [1640, 1080]])

    def test_refuses(self):
        for args in (["3", "1920x1080", "1"], ["1", "100x1080", "1"], ["1", "1920x1080", "40"], ["1", "big", "1"], ["1"]):
            with self.subTest(args=args), self.assertRaises(RuntimeError):
                self.run_it(args, [{}, {}])


class Live:
    """ft-screens' "screens" and "size": a resized screen's picture comes `late` asks afterwards."""

    def __init__(self, sizes, late=0, refuse=()):
        self.sizes, self.late, self.refuse, self.asked, self.pending = dict(sizes), late, refuse, [], []

    def ask(self, text, timeout=10.0):
        f = text.split()
        if f[0] == "size":
            self.asked.append(text)
            if int(f[1]) in self.refuse:
                raise RuntimeError("error bad screen or size")
            self.pending.append([self.late, int(f[1]), (int(f[2]), int(f[3]))])
            return "ok"
        for p in self.pending:
            p[0] -= 1
            if p[0] < 0:
                self.sizes[p[1]] = p[2]
        self.pending = [p for p in self.pending if p[0] >= 0]
        return f"ok {len(self.sizes)} " + " ".join(f"{n}:{w}x{h}:2.400" for n, (w, h) in sorted(self.sizes.items()))


class SendSizes(unittest.TestCase):
    def test_only_the_screens_that_differ(self):
        # (screen 2 a pixel off, as a scaled output's picture; screen 3 not shown yet; 101 a remote display)
        sock = Live({1: (7000, 1080), 2: (2561, 1440), 3: (0, 0), 101: (5120, 1440)})
        sent = ft_screensize.send_sizes(sock, [(1920, 1080), (2560, 1440), (1280, 720)])
        self.assertEqual((sent, sock.asked), ([1], ["size 1 1920 1080"]))

    def test_waits_for_the_picture(self):
        sock = Live({1: (7000, 1080)}, late=3)
        with mock.patch.object(ft_screensize.time, "sleep") as sleep:
            ft_screensize.send_sizes(sock, [(1921, 1080)])
        self.assertEqual(sock.asked, ["size 1 1922 1080"])
        self.assertEqual(sock.sizes[1], (1922, 1080))   # it came before send_sizes returned
        self.assertTrue(sleep.called)

    def test_gives_up_on_a_picture_that_does_not_come(self):
        sock = Live({1: (7000, 1080)}, late=10 ** 9)
        with mock.patch.object(ft_screensize.time, "sleep"):
            self.assertEqual(ft_screensize.send_sizes(sock, [(1920, 1080)], wait=0.05), [1])

    def test_a_refused_size_leaves_the_others(self):
        sock = Live({1: (7000, 1080), 2: (7000, 1080)}, refuse=(1,))
        self.assertEqual(ft_screensize.send_sizes(sock, [(100, 100), (1920, 1080)], wait=0), [2])

    def test_nothing_to_send(self):
        sock = Live({1: (1920, 1080)})
        self.assertEqual((ft_screensize.send_sizes(sock, [(1920, 1080)]), sock.asked), ([], []))


if __name__ == "__main__":
    unittest.main()
