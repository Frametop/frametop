#!/usr/bin/env python3
"""input/desk_keyboard.py and its actions, offline (no sockets).

  python3 input/test/desk-keyboard-test.py
"""
import os
import sys
from types import SimpleNamespace

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
sys.path[:0] = [os.path.join(ROOT, "input"), os.path.join(ROOT, "conf")]
import desk_keyboard as desk  # noqa: E402
import ft_input_actions  # noqa: E402
import ft_palm_menu  # noqa: E402


def test_open_while_it_says_so():
    d = desk.DeskKeyboard()
    assert not d.open(0.0)
    assert d.hello(False, 100.0) is False and not d.open(100.0)
    assert d.hello(True, 101.0) is True and d.open(101.0)      # it has just opened
    assert d.hello(True, 102.0) is False and d.open(104.9)     # still open
    assert not d.open(102.0 + desk.LAPSE)                      # gone without a word
    assert d.hello(True, 200.0) is True                        # back again


def test_its_own_keyboard_is_not_a_real_one():
    own = SimpleNamespace(path="host:desk:keyboard")
    pc = SimpleNamespace(path="host:pc:keyboard")
    real = SimpleNamespace(path="/dev/input/event7")
    assert desk.others([own, pc, real]) == [pc, real]
    assert desk.DeskKeyboard.answer(["Keychron"]) == b"deskrelay 1" and desk.DeskKeyboard.answer([]) == b"deskrelay 0"


def test_actions_are_offered_everywhere():
    for name in desk.COMMANDS:
        assert name in ft_input_actions.ACTION_LABELS and name in ft_input_actions.MENU_ACTION_NAMES
        assert name in dict(ft_palm_menu.CATALOGUE)


if __name__ == "__main__":
    for name, test in sorted(globals().items()):
        if name.startswith("test_"):
            test()
            print("ok   ", name)
    print("all passed")
