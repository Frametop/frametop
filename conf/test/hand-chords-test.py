#!/usr/bin/env python3
"""Offline test of conf/ft_hand_chords.py (what a mapped finger chord does) and of the button lists it's
about: the relay's and the pointer helper's name the same buttons.

  conf/test/hand-chords-test.py
"""
import os
import re
import sys
import unittest

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
sys.path.insert(0, os.path.join(ROOT, "conf"))
import ft_hand_chords as chords  # noqa: E402
from ft_input_actions import VR_BUTTONS  # noqa: E402

with open(os.path.join(ROOT, "pointer", "helper", "mappedbuttons.h")) as f:
    HELPER = f.read()


class HandChords(unittest.TestCase):
    def test_defaults(self):
        for conf in ({}, {chords.MAPPED: "game", chords.MAPPED_GAMES: "nope"}):
            modes = chords.Modes(conf)
            self.assertEqual((modes.outside, modes.games, modes.in_games, modes.bind_words()), ("both", "game", False, []))

    def test_words(self):
        words = {(a, b): chords.Modes({chords.MAPPED: a, chords.MAPPED_GAMES: b}).bind_words()
                 for a in chords.CHOICES[chords.MAPPED] for b in chords.CHOICES[chords.MAPPED_GAMES]}
        self.assertEqual(words[("frametop", "game")], ["+hands-only"])
        self.assertEqual(words[("both", "both")], ["+hands-games"])
        self.assertEqual(words[("frametop", "frametop")], ["+hands-only", "+hands-games-only"])
        for word in {w for ws in words.values() for w in ws}:   # the helper reads each of them
            self.assertIn(f'"{word}"', HELPER)

    def test_bound_for(self):
        self.assertEqual([chords.bind_word("right/b", c, h) for c in (1, 0) for h in (1, 0)],
                         ["right/b", "right/b@controllers", "right/b@hands", None])

    def test_one_button_list(self):
        block = re.search(r"kButtons\[\] = \{(.*?)\};", HELPER, re.S).group(1)
        self.assertEqual(sorted(re.findall(r'"([^"]+)"', block)), sorted(VR_BUTTONS))


if __name__ == "__main__":
    unittest.main()
