#!/usr/bin/env python3
"""Offline test of gamepad mode on a Steam game that reads its controller through Steam Input's actions:
which games those are (input/steamactions.py, on a temporary Steam folder), and the pad such a game's
panel gets (vrpad.GamepadMode, with a recording pad: no uinput, no Steam).

  input/test/steamactions-test.py
"""
import os
import shutil
import sys
import tempfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import steamactions  # noqa: E402
import vrpad  # noqa: E402

failures = []


def check(label, got, want):
    ok = got == want
    print(("ok    " if ok else "FAIL  ") + label + ("" if ok else f": got {got!r}, want {want!r}"), flush=True)
    if not ok:
        failures.append(label)


# ---- which games read their controller through Steam Input's actions
tmp = tempfile.mkdtemp(prefix="steamactions-test-")
steam, other = os.path.join(tmp, "Steam"), os.path.join(tmp, "sd card")


def install(library, app, folder, actions):
    """A game in a library: its manifest, its folder, and with `actions` its action list."""
    os.makedirs(os.path.join(library, "steamapps", "common", folder, "controller_config" if actions else ""))
    with open(os.path.join(library, "steamapps", f"appmanifest_{app}.acf"), "w") as f:
        f.write('"AppState"\n{\n\t"appid"\t\t"%d"\n\t"name"\t\t"A Game"\n\t"installdir"\t\t"%s"\n}\n' % (app, folder))
    if actions:
        open(os.path.join(library, "steamapps", "common", folder, "controller_config", f"game_actions_{app}.vdf"), "w").close()


install(steam, 2868840, "Slay the Spire 2", actions=True)
install(steam, 620, "Portal 2", actions=False)
install(other, 4103250, "On The Card", actions=True)
with open(os.path.join(steam, "steamapps", "libraryfolders.vdf"), "w") as f:
    f.write('"libraryfolders"\n{\n\t"0"\n\t{\n\t\t"path"\t\t"%s"\n\t}\n\t"1"\n\t{\n\t\t"path"\t\t"%s"\n\t}\n}\n' % (steam, other))
with open(os.path.join(steam, "steamapps", "appmanifest_777.acf"), "w") as f:
    f.write('"AppState"\n{\n\t"installdir"\t\t"Gone"\n}\n')  # its folder was deleted

check("a game's folder, from its manifest", steamactions.install_dir(2868840, steam),
      os.path.join(steam, "steamapps", "common", "Slay the Spire 2"))
check("a game with an action list: Steam Input's actions", steamactions.native(2868840, steam), True)
check("a game without one: a plain pad", steamactions.native(620, steam), False)
check("a game in another library", steamactions.native(4103250, steam), True)
check("a manifest whose folder is gone", (steamactions.install_dir(777, steam), steamactions.native(777, steam)), (None, False))
check("a game Steam doesn't have", steamactions.native(5, steam), False)
check("no app id", steamactions.native(0, steam), False)
check("no Steam there at all", steamactions.native(2868840, os.path.join(tmp, "nowhere")), False)
shutil.rmtree(tmp)

# ---- gamepad mode: the pad Steam takes, only for such a game's panel
pads, said, logs, asked = [], [], [], []


class FakePad:
    def __init__(self, identity):
        self.identity, self.sent = identity, []
        pads.append(self)

    def send(self, state):
        self.sent.append(state)

    def close(self):
        self.sent.append("removed")


def actions(app):
    asked.append(app)
    return app == 2868840


mode = vrpad.GamepadMode(logs.append, lambda to, m: said.append(m), FakePad, lambda on: None, sound=False,
                         steam_actions=actions)
mode.screens_word("game", 1.0, None, 2868840)
check("a Steam Input game's panel: the pad Steam takes", pads[-1].identity, vrpad.ACTIONS)
mode.reader_state((0, 0, 0, 0, 0, 0, 0), 1.1)
mode.reader_state((0, 0, 0, 32767, 0, 0, 0), 1.2)
check("its left stick is only the stick", pads[-1].sent[-1], (0, 0, 0, 32767, 0, 0, 0))
mode.screens_word("game", 2.0, None, 2868840)
check("ft-screens' word each second: asked about the game once", asked, [2868840])
mode.screens_word("game", 11.0, None, 620)
check("the pill moved to another game's panel: the first pad lets go and goes, a new one comes",
      (pads[-2].sent[-2:], pads[-1].identity, [m for m in logs if "now for" in m]),
      ([vrpad.NEUTRAL, "removed"], vrpad.STEAM, ["gamepad mode: now for a gamescope app's panel"]))
mode.screens_word(None, 12.0)
for target, app, want in (("game", 0, vrpad.STEAM), ("desktop", 0, vrpad.XBOX)):
    del asked[:]
    mode.screens_word(target, 20.0, None, app)
    check(f"{target}, not a Steam game: its usual pad, and nothing is asked", (pads[-1].identity, asked), (want, []))
    mode.screens_word(None, 21.0)

print(f"{len(failures)} failed" if failures else "all passed")
sys.exit(1 if failures else 0)
