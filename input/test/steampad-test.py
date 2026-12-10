#!/usr/bin/env python3
"""Offline test of telling Steam which game has the gamepads (input/steampad.py): the word from
ft-screens, its lease, and what Steam is asked. No Steam.

  input/test/steampad-test.py
"""
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import steampad  # noqa: E402

failures = []


def check(label, got, want):
    ok = got == want
    print(("ok    " if ok else "FAIL  ") + label + ("" if ok else f": got {got!r}, want {want!r}"), flush=True)
    if not ok:
        failures.append(label)


check("the words", [steampad.parse(w) for w in ("620", "0", "stream", "x", "-1", "4294967296")],
      [620, 0, "stream", None, None, None])
logs, answers = [], []


def evaluate(expression):
    if not answers:
        raise steampad.steamui.SteamUnreachable("gone")
    return answers.pop(0)


pad = steampad.SteamPad(logs.append, evaluate)
answers[:] = [0]
pad.step()
check("at the start Steam is asked to let go of one left over, and nothing is said", (pad.done, logs), (0, []))
pad.word(620, 10.0)
answers[:] = [620]
pad.step()
check("a game", logs, ["gamepads: Steam game 620 has them"])
pad.tick(14.9)
check("ft-screens is quiet, within the lease", pad.want, 620)
pad.step()
check("Steam goes", (pad.done, logs[-1]), (None, "gamepads: can't ask Steam (gone)"))
answers[:] = [620]
pad.step()
check("...and is asked again", (pad.done, logs[-1]), (620, "gamepads: Steam game 620 has them"))
pad.tick(15.1)
answers[:] = [0]
pad.step()
check("ft-screens went: Steam's own again", (pad.want, logs[-1]), (0, "gamepads: Steam's own again"))
check("the stream's game is Steam's to say", "MainRunningAppID" in steampad.expression("stream"), True)

print(f"{len(failures)} failed" if failures else "all passed")
sys.exit(1 if failures else 0)
