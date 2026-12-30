"""Native controller clicks use SteamVR's focus stack, without stealing input."""
import importlib.util
from pathlib import Path
import unittest
from unittest.mock import Mock, patch


ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("dashpatch", ROOT / "pointer/dashpatch/ft-dashpatch.py")
dashpatch = importlib.util.module_from_spec(spec)
spec.loader.exec_module(dashpatch)


class NativeFocusTests(unittest.TestCase):
    def setUp(self):
        self.focus = dashpatch.NativeFocus()
        self.out = Mock()

    def test_native_window_hands_typing_back_once(self):
        self.focus.update("frametop.float.1", self.out)
        self.focus.update("gamescope.gamescope-0.window.70", self.out)
        self.focus.update("gamescope.gamescope-0.window.70", self.out)
        self.out.sendto.assert_called_once_with(b"click gamescope.gamescope-0.window.70", dashpatch.SCREENS)

    def test_returning_to_native_window_after_desktop_click(self):
        for key in ("gamescope.gamescope-0.window.70", "frametop.screen.1", "gamescope.gamescope-0.window.70"):
            self.focus.update(key, self.out)
        self.assertEqual(self.out.sendto.call_count, 2)

    def test_steams_store_page_takes_typing_on_each_return(self):
        # as recorded on a Frame: the menu opens, the store's search box is clicked, then the menu closes
        page = "valve.steam.browserview_MainBrowser_2"
        for key in ("frametop.remote.101", "valve.steam.gamepadui.main", page, page, "frametop.remote.101", page):
            self.focus.update(key, self.out)
        self.assertEqual([c.args for c in self.out.sendto.call_args_list], [(f"click {page}".encode(), dashpatch.SCREENS)] * 2)

    def test_opening_the_steam_menu_leaves_typing(self):
        for key in ("frametop.remote.101", "valve.steam.gamepadui.main", "frametop.remote.101",
                    "valve.steam.gamepadui.bar", "valve.steam.gamepadui.keyboard", "valve.steam.browserview_MainBrowser_2.bar"):
            self.focus.update(key, self.out)
        self.out.sendto.assert_not_called()

    def test_our_keyboard_controls_unknown_and_cursor_do_not_steal_typing(self):
        for key in ("org.framekeyboard.panel", "frametop.float.1.bar", "frametop.frunner", "-",
                    "gamescope.gamescope-0.cursor.70", "gamescope.gamescope-0.window.70.thumb",
                    "gamescope.gamescope-0.window.70.layer1", "system.systemui"):
            self.focus.update(key, self.out)
        self.out.sendto.assert_not_called()

    def test_missing_desktop_retries_without_restarting_anything(self):
        self.out.sendto.side_effect = [OSError("desktop not running"), None]
        for _ in range(3):
            self.focus.update("gamescope.gamescope-0.window.70", self.out)
        self.assertEqual(self.out.sendto.call_count, 2)

    def test_state_reply_sends_a_key_only_when_it_is_one_token(self):
        # The watcher drops a reply that fails its check, the Gamepad mode with it.
        self.assertIn("/^\\S+$/.test(o.sOverlayKey || '')) key = o.sOverlayKey", dashpatch.STEAMVR_STATE)
        self.assertIn("let key = '-'", dashpatch.STEAMVR_STATE)

    def test_watcher_keeps_mode_protocol_and_sends_native_focus_change(self):
        ws = Mock()
        # (the first number: Steam's page in SteamVR's theater, steampage.py; it goes fourth to
        # ft-screens. The fifth: the game SteamVR's theater shows, screens/gstheater.h)
        states = ["1 0 0 0 0 4 frametop.float.1", "1 0 0 0 0 4 gamescope.gamescope-0.window.70",
                  "1 0 0 0 0 4 gamescope.gamescope-0.window.70"]
        import json
        ws.recv.side_effect = [json.dumps({"id": i, "result": {"result": {"value": v}}})
                               for i, v in enumerate(states, 1)]
        with patch.object(dashpatch.socket, "socket", return_value=self.out), \
             patch.object(dashpatch, "dashboard", return_value="ws://test"), \
             patch.object(dashpatch, "_WebSocket", return_value=ws), \
             patch.object(dashpatch.time, "sleep", side_effect=[None, None, None, StopIteration]), \
             patch.object(dashpatch.time, "monotonic", return_value=10):
            with self.assertRaises(StopIteration):
                dashpatch.watch_steamvr()
        self.assertEqual([c.args[0] for c in self.out.sendto.call_args_list],
                         [b"steamvrmode 0 0 0 1 0 4", b"click gamescope.gamescope-0.window.70"])

    def test_watcher_passes_the_game_in_the_theater(self):
        ws = Mock()
        import json
        ws.recv.side_effect = [json.dumps({"id": 1, "result": {"result": {"value": "0 0 2868840 0 2868840 6 -"}}})]
        with patch.object(dashpatch.socket, "socket", return_value=self.out), \
             patch.object(dashpatch, "dashboard", return_value="ws://test"), \
             patch.object(dashpatch, "_WebSocket", return_value=ws), \
             patch.object(dashpatch.time, "sleep", side_effect=[None, StopIteration]), \
             patch.object(dashpatch.time, "monotonic", return_value=10):
            with self.assertRaises(StopIteration):
                dashpatch.watch_steamvr()
        self.assertEqual([c.args[0] for c in self.out.sendto.call_args_list],
                         [b"steamvrmode 0 2868840 0 0 2868840 6"])

    def test_state_reads_the_theater_frames_games(self):
        self.assertIn("m_rgTheaterFrameStack", dashpatch.STEAMVR_STATE)
        self.assertIn("p.summonOverlayKey", dashpatch.STEAMVR_STATE)


if __name__ == "__main__":
    unittest.main()
