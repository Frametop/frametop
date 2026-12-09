#!/usr/bin/env python3
"""handsinput: turn the hands' input on when hand tracking is installed.

  python3 hands/handsinput.py default   # hands/run.sh install runs it

The example config ships POINTER_HANDS=0, as a Frametop without hand tracking has no hands to
read. With hand tracking installed that left tracked hands that did nothing: no pinch, ray or
touch, and no palm menu, which needs the pointer helper's word on which hands are bare (user,
2026-12-09). `default` sets POINTER_HANDS=1, which turns on all three of handsmode.METHODS, as
POINTER_GAZE_PINCH, POINTER_HAND_RAY and HANDS_NEAR are on by default.

It runs at every install and update, so it leaves a choice alone. A choice shows in the file: what
Frametop Settings writes (ft_conf.set_value) never reads as the example's line does, and neither
does what this writes, so switching the hands off on the Hands page lasts. Direct touch on its own
(HANDS_NEAR=on or force, which works the palm menu too) is left as it is as well.

On the host, system Python, standard library only.
"""
import os
import re
import socket
import sys

import handsmode  # its path setup finds conf/ for ft_conf
import ft_conf

RELAY = "\0frametop_relay"
KEY = "POINTER_HANDS"
# session/frametop.conf.example's line (tests/test_handsinput.py checks that it still is)
EXAMPLE = ("POINTER_HANDS=0            # 1 = pinches click (on the release; hold and move to nudge the pointer "
           "first) and grips press and drag, with hand tracking")


def untouched(text):
    """Whether the config still sets KEY as the example does, or doesn't set it at all."""
    sets = re.compile(r"[ \t]*" + KEY + r"[ \t]*=")
    lines = [line for line in text.split("\n") if sets.match(line)]
    return not lines or lines[-1].rstrip("\r") == EXAMPLE


def tell_relay():
    """The input relay rereads frametop.conf, and the pointer helper with it."""
    s = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
    try:
        s.sendto(b"reload", RELAY)
    except OSError:
        pass  # not running: it reads the config when it starts
    finally:
        s.close()


def default(path=handsmode.CONF_PATH, tell=tell_relay):
    """The install's step. Returns the line to show."""
    try:
        with open(path, encoding="utf-8", errors="surrogateescape", newline="") as f:
            text = f.read()
    except FileNotFoundError:
        text = ""
    conf = ft_conf.parse(text, warn=None)
    if any(handsmode.methods_of(conf).values()):
        return "hand input: on (Frametop Settings' Hands page)."
    if not untouched(text):
        return "hand input: off, as chosen before (Frametop Settings' Hands page)."
    ft_conf.set_value(KEY, "1", path)
    tell()
    return "hand input: on (the default; Frametop Settings' Hands page changes it)."


def main(argv):
    if argv != ["default"]:
        print("usage: handsinput.py default", file=sys.stderr)
        return 2
    try:
        print(default())
    except OSError as e:
        print(f"handsinput: {handsmode.CONF_PATH}: {e.strerror or e}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
