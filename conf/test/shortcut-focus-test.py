#!/usr/bin/env python3
"""The list of what gets the keyboard shortcuts (conf/ft_shortcut_focus.py), offline: what an entry, no
entry and a broken file mean, how a switch is saved, and which computer a remote display is of.

  conf/test/shortcut-focus-test.py
"""
import json
import os
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import ft_shortcut_focus as focus  # noqa: E402
import ft_store  # noqa: E402
from ft_input_actions import releases  # noqa: E402

failed = 0


def check(what, got, want):
    global failed
    ok = got == want
    failed += not ok
    print(f"{'ok  ' if ok else 'FAIL'}  {what}" + ("" if ok else f": got {got!r}, want {want!r}"))


rules = {"shortcut_focus": {"apps": {"kate": True, "helio": False, "odd": 1}, "computers": {"dody": False}}}
check("an app with no switch: as it asks", (focus.app_gets(rules, "x", True), focus.app_gets(rules, "x", False)), (True, False))
check("the user's switch beats what the app asks", (focus.app_gets(rules, "kate", False), focus.app_gets(rules, "helio", True)), (True, False))
check("a computer: on unless switched off", (focus.computer_gets(rules, "dody"), focus.computer_gets(rules, "mac")), (False, True))
check("an entry that isn't true or false: none", focus.app_gets(rules, "odd", False), False)
for broken in ({}, {"shortcut_focus": []}, {"shortcut_focus": {"apps": [], "computers": 3}}, None):
    check(f"rules with {broken!r}: the defaults", (focus.app_gets(broken, "a", True), focus.app_gets(broken, "a", False),
                                                   focus.computer_gets(broken, "c")), (True, False, True))
check("what an app's desktop file says", [focus.asks(v) for v in ("app", " App ", "frametop", "", None)], [True, True, False, False, False])
check("never an app's", sorted(focus.RESERVED), ["dictate", "dictate_hold", "release_keys"])

layout = {"hosts": [{"name": "dody", "address": "192.0.2.7", "displays": [{"id": "d1", "client": "frame-1"}, {"id": "d2"}]},
                    {"address": "192.0.2.9", "displays": [{"client": "frame-2"}]}, "junk", {"displays": 4}]}
check("the layout's computers", focus.computers(layout), ["dody", "192.0.2.9"])
check("which one a display is of", [focus.computer_of(layout, c) for c in ("frame-1", "frame-2", "gone")],
      ["dody", "192.0.2.9", "gone"])
twins = {"hosts": [{"name": "Frametop-Office", "displays": [{"id": "frametop-office-virtual", "client": "frametop-frametop-office-virtual"}]},
                   {"name": "Office", "displays": [{"id": "office-virtual", "client": "frametop-office-virtual"}]}]}
check("another computer's display with the client's name as its id isn't it", focus.computer_of(twins, "frametop-office-virtual"), "Office")
macs = {"hosts": [{"name": "Work", "address": "192.0.2.7", "displays": [{"client": "frame"}]},
                  {"name": "Home", "address": "192.0.2.8", "displays": [{"client": "frame"}]}]}
check("two computers with one client name: by address, with its port or without",
      [focus.computer_of(macs, "frame", at) for at in ("192.0.2.7", "192.0.2.8", "192.0.2.8:5901", "", "192.0.2.9")], ["Work", "Home", "Home", "Work", "Work"])
macs["hosts"].insert(0, {"name": "Blank", "address": "", "displays": [{"client": "frame"}]})
check("...one with no address is never it", focus.computer_of(macs, "frame", "192.0.2.8"), "Home")
check("no layout", (focus.computers({}), focus.computer_of({}, "frame-1")), ([], "frame-1"))

path = os.path.join(tempfile.mkdtemp(prefix="ft-shortcut-focus-test-"), "rules.json")
watched = focus.Watched(path)
check("no file: nothing", watched(), {})
focus.save(path, focus.APPS, "kate", True)
check("saved in a new file, and read again as it changed", watched(), {"shortcut_focus": {"apps": {"kate": True}}})
with open(path, "w") as f:
    json.dump({"key_bindings": {"125": "x"}, "shortcut_focus": {"apps": {"kate": True}}}, f)
focus.save(path, focus.COMPUTERS, "dody", False)
check("the rest of the file stays", watched(), {"key_bindings": {"125": "x"}, "shortcut_focus": {"apps": {"kate": True}, "computers": {"dody": False}}})
focus.save(path, focus.APPS, "kate", None)
check("taken off", watched()["shortcut_focus"]["apps"], {})
with open(path, "w") as f:
    f.write("{broken")
try:
    focus.save(path, focus.APPS, "kate", True)
    check("a file that doesn't read isn't written over", "saved", "refused")
except ft_store.StoreError:
    with open(path) as f:
        check("a file that doesn't read isn't written over", f.read(), "{broken")
check("...and leaves what was read before", watched(), {"key_bindings": {"125": "x"}, "shortcut_focus": {"apps": {}, "computers": {"dody": False}}})
check("...or nothing, the first time", focus.Watched(path)(), {})

with open(path, "w") as f:
    f.write("{}")
with ft_store.locked(path):  # (another program has it: the relay's loop can't wait long)
    try:  # (a program of its own: a fork has this one's word that it holds the lock)
        said = subprocess.run([sys.executable, "-c", "import sys; sys.path.insert(0, sys.argv[1]); import ft_shortcut_focus as f, ft_store\n"
                               "try: f.save(sys.argv[2], f.APPS, 'kate', True)\nexcept ft_store.StoreError as e: print(e)",
                               os.path.dirname(focus.__file__), path], stdout=subprocess.PIPE, text=True, timeout=8).stdout
    except subprocess.TimeoutExpired:
        said = "still waiting after 8 s"
check("a file another program keeps locked: given up on soon", "another program kept it locked for 0.2 s" in said or said, True)

# ft_input_actions.releases: as the relay reads release_keys.
bound = {"29+42+56+1": "release_keys", "125+57": "frunner"}
check("release_keys, with more modifiers held too", [releases(c, bound) for c in ("29+42+56+1", "29+42+56+125+1", "29+42+1", "125+57", "1")],
      [True, True, False, False, False])
check("a combination with a binding of its own isn't it", releases("29+42+56+125+1", {**bound, "29+42+56+125+1": "frunner"}), False)
alone = {"88": "release_keys", "29": "release_keys"}
check("a right-hand key's tap is the left one's, unless it has its own",
      (releases("97", alone), releases("97", {**alone, "97": "dictate"}), releases("125+88", alone)), (True, False, False))

sys.exit(1 if failed else 0)
