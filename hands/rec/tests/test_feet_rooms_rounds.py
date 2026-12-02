#!/usr/bin/env python3
"""Tests for the feet and rooms rounds of 2026-11-30 (DESIGN.md "Bounties"): bare feet seen from above so the
tracker stops taking a foot for a hand, and the same hand steps and taps in two rooms with the lights on and off.

  python3 -m hands.rec.tests.test_feet_rooms_rounds
"""
import json
import unittest

from hands.rec import session


def plans(script, seeds=8):
    """The round's plan for a few sessions: the mixes are drawn, so each seed is one session."""
    out = []
    for seed in range(seeds):
        plan, skipped = session.build_plan(script, {}, seed=seed)
        assert skipped == [], skipped
        out.append(plan)
    return out


class FeetRoomsTest(unittest.TestCase):
    def round(self, name):
        """A round as the board and the dataset carry it: 30 sets a second, the no-hands check first, and it
        passes check_round, so a recorder that doesn't ship it can still run it from the dataset."""
        script = session.load_script(session.bounty_script(name))
        self.assertEqual(script.get("record_hz"), 30, name)
        self.assertEqual(session.check_round(name, json.loads(json.dumps(script))), script)
        self.assertEqual(script["sections"][0]["id"], "hand-size", name)
        return script

    def test_board(self):
        """Feet is high, rooms normal (user, 2026-11-30); both name their own script."""
        board = {b["id"]: b for b in session.load_board()["bounties"]}
        self.assertEqual((board["feet"]["priority"], board["feet"]["script"]), ("high", "feet"))
        self.assertEqual((board["rooms"]["priority"], board["rooms"]["script"]), ("normal", "rooms"))
        self.assertIn("Bare feet", board["feet"]["blurb"])
        self.assertIn("lights on and then off", board["rooms"]["blurb"])

    def test_feet(self):
        """Bare feet only, sitting then standing. The steps with only the feet in view ask for no hands, so any
        hand found there is a foot taken for one; both introductions say to carry on when the panel says it sees
        a hand. Hands come back in one step of each part and in the scene, with the feet in view behind them, on
        a window low enough that the head looks down at the feet."""
        script = self.round("feet")
        self.assertIn("bare feet", script["welcome"]["text"])
        for plan in plans(script):
            self.assertEqual([s["id"] for s in plan], ["hand-size", "seated", "standing", "feet-taps"])
            self.assertEqual([s["kind"] for s in plan], ["prompts", "prompts", "prompts", "scene"])
            for sec in plan[1:3]:
                self.assertIn("carry on", script["sections"][[s["id"] for s in plan].index(sec["id"])]["intro"])
                hands = {p["id"].split("/")[1]: p["hands"] for p in sec["prompts"]}
                self.assertEqual(hands.pop("hands"), "both", sec["id"])
                self.assertEqual(set(hands.values()), {"none"}, sec["id"])
                self.assertGreaterEqual(len(hands), 3, sec["id"])
            for p in plan[3]["prompts"]:
                self.assertIn("feet", p["text"], p["id"])
                for w in p["scene"]["windows"]:
                    self.assertLessEqual(w["at"][1], -0.6, p["id"])   # looking down: the feet in view
            self.assertEqual([p["hands"] for p in plan[3]["prompts"]], ["right", "left", "both"])
        for sec in script["sections"][1:3]:
            for p in sec["prompts"]:
                for w in p.get("switch") or []:   # a switch to the other foot says so on the panel
                    if "right" in p["text"]:
                        self.assertEqual(w["text"], p["text"].replace("right", "\0").replace("left", "right")
                                         .replace("\0", "left"), p["id"])
        self.assertLessEqual(session.plan_seconds(script, plans(script, 1)[0], worst=True), 5 * 60)

    def test_rooms(self):
        """Two rooms, lights on then off in each: four places in order, each a section of the same three steps
        (the steps don't change, the place does) and a scene section of L/R taps, so the place and light of
        every step is in its id. Only the first place's introduction and the third's ask to move; the
        lights-on ones ask for open curtains by day, the lights-off ones for closed ones."""
        script = self.round("rooms")
        places = ["room1-on", "room1-off", "room2-on", "room2-off"]
        intro = {s["id"]: s["intro"] for s in script["sections"]}
        for plan in plans(script):
            self.assertEqual([s["id"] for s in plan],
                             ["hand-size"] + [x for p in places for x in (p, p + "-taps")])
            steps = None
            for place in places:
                sec = next(s for s in plan if s["id"] == place)
                mine = [(p["id"], p["hands"], p["text"]) for p in sec["prompts"]]
                self.assertTrue(all(i.startswith(place + "/") for i, _, _ in mine), place)
                same = [(i.split("/")[1], h, t) for i, h, t in mine]
                self.assertEqual(same, steps or same, place)
                steps = same
                taps = next(s for s in plan if s["id"] == place + "-taps")
                self.assertEqual(taps["kind"], "scene")
                self.assertEqual([p["hands"] for p in taps["prompts"]], ["both"])
                self.assertTrue({a["label"] for a in taps["prompts"][0]["scene"]["acts"] if a["gesture"] != "rest"}
                                <= {"L", "R"}, place)
        for place in places:
            lit = place.endswith("-on")
            self.assertIn("lights on" if lit else "lights off", intro[place], place)
            self.assertIn("open the curtains" if lit else "close the curtains", intro[place], place)
        self.assertIn("Go to the first room", intro["room1-on"])
        self.assertIn("Move to a second room", intro["room2-on"])
        self.assertIn("Stay in this room", intro["room1-off"])
        self.assertIn("Stay in this room", intro["room2-off"])
        self.assertLessEqual(session.plan_seconds(script, plans(script, 1)[0], worst=True), 6 * 60)


if __name__ == "__main__":
    unittest.main()
